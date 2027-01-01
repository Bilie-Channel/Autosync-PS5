// Autosync PS5 v0.2 — automatic backup on activation.
// Every time the payload starts, a background thread backs up every
// trophy set of every profile, but only creates a new dated backup
// (yyyyMMdd-HHmmss, the existing convention) when the set actually
// changed since the last automatic backup. "original" and "auto" are
// never touched. Included from webpanel.h after tm_save; depends only
// on tm_files/tm_flat/tm_bakdir/tm_save/tm_db_busy, trophy_npwr_ok
// and file_exists, so the logic can be host-tested.
//
// v1.4.8 (Fernando: conquista nova nao criava backup): duas causas
// possiveis, as duas corrigidas. (1) O hash cobria so os arquivos de
// estado e ignorava o tracker.db inteiro — mas e nele que a contagem
// de desbloqueados/progresso do jogo muda na conquista, e os arquivos
// de estado podem nao ter mudado ainda (ou nem mudar) nesse momento.
// Agora a linha do jogo no tracker (contagens + progresso, nao o
// banco inteiro) entra no hash. (2) A verificacao so rodava na
// ativacao: com o ELF no autoloader, ele carrega uma vez no boot e a
// conquista durante o jogo nunca era vista ate reiniciar/reativar.
// Agora a rodada se repete a cada 5 minutos enquanto o payload esta
// residente, entao a conquista vira backup datado + upload sozinha,
// e a rodada seguinte nao duplica (hash gravado confere).

#ifndef TM_HOME
#define TM_HOME "/user/home"
#endif
#ifndef TM_DB
#define TM_DB "trophy_ui/trophy_tracker.db"
#endif
#define CLOUD_AUTO_PERIOD_SECS 300
#define CLOUD_AUTO_DIR   TM_ROOT "/cloud"
#define CLOUD_AUTO_STATE CLOUD_AUTO_DIR "/auto_state.txt"
#define CLOUD_AUTO_LOG   TM_ROOT "/logs/autobackup.log"

static pthread_mutex_t g_cloud_auto_mtx = PTHREAD_MUTEX_INITIALIZER;
static char g_cloud_auto_status[320] =
    "Backup autom\xc3\xa1tico na ativa\xc3\xa7\xc3\xa3o: aguardando a primeira rodada...";
static volatile int g_cloud_auto_started = 0;
static volatile int g_cloud_auto_running = 0;
static volatile int g_cloud_auto_done = 0;   // saves automaticos esperam isto
static int cloud_auto_running(void) { return g_cloud_auto_running; }
// Defined in cloudupload.h (stage 4): upload pass after the backup pass.
static void cloud_sync_kick(void);

static void cloud_auto_set_status(const char *s) {
    pthread_mutex_lock(&g_cloud_auto_mtx);
    snprintf(g_cloud_auto_status, sizeof(g_cloud_auto_status), "%s", s);
    pthread_mutex_unlock(&g_cloud_auto_mtx);
}

// Plain-text status for the panel's Nuvem bar (POST /cloudstatus).
static size_t cloud_auto_status(char *out, size_t cap) {
    pthread_mutex_lock(&g_cloud_auto_mtx);
    size_t n = snprintf(out, cap, "%s", g_cloud_auto_status);
    pthread_mutex_unlock(&g_cloud_auto_mtx);
    return n < cap ? n : cap - 1;
}

static void cloud_auto_log(const char *fmt, ...) {
    mkdir(TM_ROOT, 0755);
    mkdir(TM_ROOT "/logs", 0755);
    FILE *f = fopen(CLOUD_AUTO_LOG, "a");
    if (!f) return;
    time_t now = time(NULL); char when[32]; struct tm tmv;
    gmtime_r(&now, &tmv); strftime(when, sizeof(when), "%F %T", &tmv);
    fprintf(f, "%s UTC ", when);
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f);
    fclose(f);
}

// FNV-1a 64 over the set's state files (name, size, contents; a missing
// file contributes a marker). The whole tracker.db stays excluded (it
// is the whole profile database: any other game would mark every set
// changed), but this set's own tracker row is mixed in separately
// below. Returns files present.
static int cloud_auto_hash(const char *uid, const char *npwr, int ps4,
                           const char *backup_name, uint64_t *out) {
    char f[4][128], path[PATH_MAX], flat[128], bakdir[PATH_MAX] = "";
    int n = tm_files(npwr, ps4, f), present = 0;
    uint64_t h = 1469598103934665603ULL;
    if (backup_name) tm_bakdir(bakdir, sizeof(bakdir), npwr, uid, backup_name);
    for (int i = 0; i < n; i++) {
        tm_flat(flat, sizeof(flat), f[i]);
        if (backup_name) snprintf(path, sizeof(path), "%s/%s", bakdir, flat);
        else snprintf(path, sizeof(path), TM_HOME "/%s/%s", uid, f[i]);
        for (const char *p = flat; *p; p++) { h ^= (uint8_t)*p; h *= 1099511628211ULL; }
        FILE *in = fopen(path, "rb");
        if (!in) { h ^= 0xFF; h *= 1099511628211ULL; continue; }
        present++;
        uint8_t buf[16384]; size_t r; uint64_t size = 0;
        while ((r = fread(buf, 1, sizeof(buf), in)) > 0) {
            size += r;
            for (size_t k = 0; k < r; k++) { h ^= buf[k]; h *= 1099511628211ULL; }
        }
        fclose(in);
        for (int k = 0; k < 8; k++) { h ^= (uint8_t)(size >> (8 * k)); h *= 1099511628211ULL; }
    }
    *out = h;
    return present;
}

static uint64_t cloud_auto_mix(uint64_t h, uint64_t v) {
    for (int k = 0; k < 8; k++) {
        h ^= (uint8_t)(v >> (8 * k));
        h *= 1099511628211ULL;
    }
    return h;
}

// This set's row in a tracker database (live profile db when db_path
// is NULL, a backup's tracker.db otherwise): unlocked counts per grade
// + progress. That is exactly what an unlock changes first; the state
// files may lag behind it. Returns 1 and a signature when the row was
// read, 0 when there is no database/row (signature then 0).
static int cloud_auto_tracker_sig(const char *uid, const char *npwr,
                                  int ps4, const char *db_path,
                                  uint64_t *out) {
    char path[PATH_MAX], key[48];
    *out = 0;
    if (db_path) snprintf(path, sizeof(path), "%s", db_path);
    else snprintf(path, sizeof(path), TM_HOME "/%s/" TM_DB, uid);
    if (!file_exists(path)) return 0;
    snprintf(key, sizeof(key), "%s:%s", ps4 ? "10" : "20", npwr);
    sqlite3 *db = NULL; sqlite3_stmt *q = NULL;
    int found = 0;
    if (sqlite3_open_v2(path, &db, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK &&
        sqlite3_prepare_v2(db,
            "SELECT IFNULL(unlocked_platinum_num,0),"
            "IFNULL(unlocked_gold_num,0),IFNULL(unlocked_silver_num,0),"
            "IFNULL(unlocked_bronze_num,0),IFNULL(progress,0) "
            "FROM title_records WHERE titleid=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, key, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(q) == SQLITE_ROW) {
            uint64_t h = 1469598103934665603ULL;
            for (int i = 0; i < 5; i++)
                h = cloud_auto_mix(h, (uint64_t)(uint32_t)
                                      sqlite3_column_int(q, i));
            *out = h;
            found = 1;
        }
    }
    sqlite3_finalize(q);
    if (db) sqlite3_close(db);
    return found;
}

// Full change signature of the live set: state files + tracker row.
// *state_out gets the files-only hash (what an existing backup folder
// can be compared by). Returns files present.
static int cloud_auto_full_hash(const char *uid, const char *npwr, int ps4,
                                uint64_t *state_out, uint64_t *full_out) {
    uint64_t state = 0, sig = 0;
    int present = cloud_auto_hash(uid, npwr, ps4, NULL, &state);
    int have_row = cloud_auto_tracker_sig(uid, npwr, ps4, NULL, &sig);
    uint64_t full = cloud_auto_mix(state, have_row ? sig : 0xA5A5A5A5ULL);
    if (state_out) *state_out = state;
    if (full_out) *full_out = full;
    return present;
}

// Hash manifest: one line per set, uid|npwr|ps4|hash|backup-name.
typedef struct { char uid[9], npwr[13], name[32]; int ps4; uint64_t hash; } cloud_auto_entry_t;
static cloud_auto_entry_t *g_cloud_auto_entries = NULL;
static int g_cloud_auto_count = 0, g_cloud_auto_cap = 0;

static cloud_auto_entry_t *cloud_auto_find(const char *uid, const char *npwr, int ps4) {
    for (int i = 0; i < g_cloud_auto_count; i++) {
        cloud_auto_entry_t *e = &g_cloud_auto_entries[i];
        if (e->ps4 == ps4 && !strcmp(e->uid, uid) && !strcmp(e->npwr, npwr)) return e;
    }
    return NULL;
}

static void cloud_auto_record(const char *uid, const char *npwr, int ps4,
                              uint64_t hash, const char *name) {
    cloud_auto_entry_t *e = cloud_auto_find(uid, npwr, ps4);
    if (!e) {
        if (g_cloud_auto_count == g_cloud_auto_cap) {
            int cap = g_cloud_auto_cap ? g_cloud_auto_cap * 2 : 64;
            cloud_auto_entry_t *p = realloc(g_cloud_auto_entries, cap * sizeof(*p));
            if (!p) return;
            g_cloud_auto_entries = p; g_cloud_auto_cap = cap;
        }
        e = &g_cloud_auto_entries[g_cloud_auto_count++];
        snprintf(e->uid, sizeof(e->uid), "%s", uid);
        snprintf(e->npwr, sizeof(e->npwr), "%s", npwr);
        e->ps4 = ps4;
    }
    e->hash = hash;
    snprintf(e->name, sizeof(e->name), "%s", name);
}

static void cloud_auto_load_state(void) {
    g_cloud_auto_count = 0;   // periodic passes reload; never duplicate
    FILE *f = fopen(CLOUD_AUTO_STATE, "r");
    if (!f) return;
    char line[160], uid[16], npwr[24], name[32];
    int ps4; unsigned long long hash;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%15[^|]|%23[^|]|%d|%llx|%31s", uid, npwr, &ps4, &hash, name) == 5 &&
            strlen(uid) == 8 && trophy_npwr_ok(npwr))
            cloud_auto_record(uid, npwr, ps4, (uint64_t)hash, name);
    }
    fclose(f);
}

static void cloud_auto_save_state(void) {
    mkdir(TM_ROOT, 0755);
    mkdir(CLOUD_AUTO_DIR, 0700);
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof(tmp), CLOUD_AUTO_STATE ".tmp");
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    for (int i = 0; i < g_cloud_auto_count; i++) {
        cloud_auto_entry_t *e = &g_cloud_auto_entries[i];
        fprintf(f, "%s|%s|%d|%llx|%s\n", e->uid, e->npwr, e->ps4,
                (unsigned long long)e->hash, e->name);
    }
    if (fclose(f) == 0) rename(tmp, CLOUD_AUTO_STATE);
    else unlink(tmp);
}

// If an existing backup (dated, "auto" or "original") already holds
// exactly this state — same state files AND same tracker row for this
// set — its name is returned so no duplicate is created. This keeps
// the first activation from re-backing-up everything already backed
// up by hand, without hiding an unlock that only moved the tracker
// counts (state files equal, tracker row different: NOT existing).
static int cloud_auto_existing(const char *uid, const char *npwr, int ps4,
                               uint64_t state_hash, uint64_t live_sig,
                               int live_have_row,
                               char *name_out, size_t name_sz) {
    char dir[PATH_MAX], path[PATH_MAX];
    tm_bakdir(dir, sizeof(dir), npwr, uid, NULL);
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *e; int found = 0;
    while (!found && (e = readdir(d))) {
        const char *name = e->d_name;
        int dated = strlen(name) == 15 && name[8] == '-' &&
                    strspn(name, "0123456789-") == 15;
        if (!dated && strcmp(name, "auto") && strcmp(name, "original")) continue;
        snprintf(path, sizeof(path), "%s/%s", dir, name);
        struct stat st;
        if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        uint64_t bh;
        if (cloud_auto_hash(uid, npwr, ps4, name, &bh) == 0 ||
            bh != state_hash)
            continue;
        char dbp[PATH_MAX];
        snprintf(dbp, sizeof(dbp), "%s/tracker.db", path);
        uint64_t bsig = 0;
        int b_have = cloud_auto_tracker_sig(uid, npwr, ps4, dbp, &bsig);
        if (b_have == live_have_row && (!b_have || bsig == live_sig)) {
            snprintf(name_out, name_sz, "%s", name);
            found = 1;
        }
    }
    closedir(d);
    return found;
}

typedef struct { char uid[9], npwr[13]; int ps4; } cloud_auto_set_t;

static void cloud_auto_add(cloud_auto_set_t **sets, int *count, int *cap,
                           const char *uid, const char *npwr, int ps4) {
    for (int i = 0; i < *count; i++)
        if ((*sets)[i].ps4 == ps4 && !strcmp((*sets)[i].uid, uid) &&
            !strcmp((*sets)[i].npwr, npwr)) return;
    if (*count == *cap) {
        int c = *cap ? *cap * 2 : 64;
        cloud_auto_set_t *p = realloc(*sets, c * sizeof(*p));
        if (!p) return;
        *sets = p; *cap = c;
    }
    cloud_auto_set_t *s = &(*sets)[(*count)++];
    snprintf(s->uid, sizeof(s->uid), "%s", uid);
    snprintf(s->npwr, sizeof(s->npwr), "%s", npwr);
    s->ps4 = ps4;
}

// Every set of every profile, from the trophy folders themselves (no
// tracker database involved, so a busy database cannot hide a set).
static int cloud_auto_enumerate(cloud_auto_set_t **sets) {
    static const char *const p5dirs[] = {
        "trophy2/nobackup/data", "np_uds/nobackup/stats",
        "np_uds/nobackup/data", "np_uds/nobackup/events",
    };
    int count = 0, cap = 0;
    *sets = NULL;
    DIR *home = opendir(TM_HOME);
    struct dirent *u;
    while (home && (u = readdir(home))) {
        if (strlen(u->d_name) != 8 || strspn(u->d_name, "0123456789abcdefABCDEF") != 8) continue;
        for (int k = 0; k < 4; k++) {
            char base[PATH_MAX];
            snprintf(base, sizeof(base), TM_HOME "/%s/%s", u->d_name, p5dirs[k]);
            DIR *d = opendir(base); struct dirent *e;
            while (d && (e = readdir(d)))
                if (trophy_npwr_ok(e->d_name))
                    cloud_auto_add(sets, &count, &cap, u->d_name, e->d_name, 0);
            if (d) closedir(d);
        }
        char base[PATH_MAX];
        snprintf(base, sizeof(base), TM_HOME "/%s/trophy/data", u->d_name);
        DIR *d = opendir(base); struct dirent *e;
        while (d && (e = readdir(d))) {
            if (!trophy_npwr_ok(e->d_name)) continue;
            char img[PATH_MAX];
            snprintf(img, sizeof(img), "%s/%s/trophy.img", base, e->d_name);
            if (file_exists(img))
                cloud_auto_add(sets, &count, &cap, u->d_name, e->d_name, 1);
        }
        if (d) closedir(d);
    }
    if (home) closedir(home);
    return count;
}

// One full pass. Returns backups created; counts go to the status line.
static int cloud_auto_run(int *checked, int *unchanged, int *skipped) {
    cloud_auto_set_t *sets = NULL;
    int total = cloud_auto_enumerate(&sets);
    *checked = *unchanged = *skipped = 0;
    int created = 0;
    cloud_auto_load_state();
    for (int i = 0; i < total; i++) {
        const char *uid = sets[i].uid, *npwr = sets[i].npwr;
        int ps4 = sets[i].ps4;
        // Tracker busy (unlock being written right now): wait briefly,
        // then skip WITHOUT recording anything — the next periodic
        // pass retries, so a busy moment can never swallow an unlock.
        for (int t = 0; t < 10 && tm_db_busy(uid); t++) usleep(500000);
        if (tm_db_busy(uid)) {
            (*checked)++; (*skipped)++;
            cloud_auto_log("skip %s %s ps4=%d: tracker db busy", uid, npwr, ps4);
            continue;
        }
        uint64_t state_hash, hash, sig = 0;
        if (cloud_auto_full_hash(uid, npwr, ps4, &state_hash, &hash) == 0)
            continue;   // no data yet
        int have_row = cloud_auto_tracker_sig(uid, npwr, ps4, NULL, &sig);
        (*checked)++;
        cloud_auto_entry_t *e = cloud_auto_find(uid, npwr, ps4);
        if (e && e->hash == hash) {
            char dir[PATH_MAX]; struct stat st;
            tm_bakdir(dir, sizeof(dir), npwr, uid, e->name);
            if (stat(dir, &st) == 0) { (*unchanged)++; continue; }
            // recorded backup was deleted: fall through and recreate it
        }
        char existing[32];
        if (cloud_auto_existing(uid, npwr, ps4, state_hash, sig, have_row,
                                existing, sizeof(existing))) {
            cloud_auto_record(uid, npwr, ps4, hash, existing);
            cloud_auto_save_state();
            (*unchanged)++;
            continue;
        }
        // Changed. Confirm it is stable before copying: an unlock
        // still being written must not produce a torn backup, and a
        // still-moving set is simply retried next pass (nothing is
        // recorded, so the change is not lost).
        sleep(2);
        uint64_t state2, hash2;
        cloud_auto_full_hash(uid, npwr, ps4, &state2, &hash2);
        if (hash2 != hash || tm_db_busy(uid)) {
            (*skipped)++;
            cloud_auto_log("skip %s %s ps4=%d: state still moving",
                           uid, npwr, ps4);
            continue;
        }
        // Dated name, existing convention; step the second if taken
        // (same set as PS4+PS5, or two activations in one second).
        char name[32] = "", dir[PATH_MAX];
        time_t when = time(NULL);
        for (int t = 0; t < 30; t++) {
            struct tm tmv; localtime_r(&when, &tmv);
            strftime(name, sizeof(name), "%Y%m%d-%H%M%S", &tmv);
            tm_bakdir(dir, sizeof(dir), npwr, uid, name);
            struct stat st;
            if (stat(dir, &st) != 0) break;
            when++;
            name[0] = 0;
        }
        int r = name[0] ? tm_save(npwr, uid, ps4, name) : -1;
        if (r > 0) {
            // Record the live full signature after saving (state files
            // + tracker row): the next pass/activation then sees the
            // same signature and creates no duplicate. Saved to disk
            // immediately, like the saves auto-backup.
            uint64_t live_state, live_full;
            if (cloud_auto_full_hash(uid, npwr, ps4,
                                     &live_state, &live_full) > 0)
                hash = live_full;
            cloud_auto_record(uid, npwr, ps4, hash, name);
            cloud_auto_save_state();
            created++;
            cloud_auto_log("backup %s %s ps4=%d -> %s (%d files)", uid, npwr, ps4, name, r);
        } else {
            (*skipped)++;
            cloud_auto_log("skip %s %s ps4=%d: tm_save=%d", uid, npwr, ps4, r);
        }
    }
    cloud_auto_save_state();
    free(sets);
    return created;
}

static void *cloud_auto_thread(void *arg) {
    (void)arg;
    sleep(2);   // panel and startup notification first
    // v1.4.8: first pass on activation, then every 5 minutes while
    // resident — an unlock during play becomes a dated backup +
    // upload by itself, no reboot/reactivation needed. g_busy only
    // covers each pass, never the sleep between passes.
    for (;;) {
    __sync_fetch_and_add(&g_busy, 1);
    g_cloud_auto_running = 1;
    cloud_auto_set_status(tr4("Verificando trof\xc3\xa9us\xe2\x80\xa6","Checking trophies\xe2\x80\xa6","Comprobando trofeos\xe2\x80\xa6","جارٍ التحقق من الجوائز…"));
    int checked, unchanged, skipped;
    int created = cloud_auto_run(&checked, &unchanged, &skipped);
    char when[16], status[320];
    time_t now = time(NULL); struct tm tmv;
    localtime_r(&now, &tmv); strftime(when, sizeof(when), "%H:%M", &tmv);
    // Linha curta (Fernando: sem detalhes): "63 jogos \xc2\xb7 sem
    // mudan\xc3\xa7" "a \xc2\xb7 21:11" / "63 jogos \xc2\xb7 2 novos \xc2\xb7 21:11".
    char skipped_text[64] = "";
    if (skipped > 0)
        snprintf(skipped_text, sizeof(skipped_text),
                 " \xc2\xb7 %d %s", skipped,
                 skipped == 1 ? "pulado" : "pulados");
    if (checked == 0)
        snprintf(status, sizeof(status), "Nenhum jogo%s \xc2\xb7 %s",
                 skipped_text, when);
    else if (created == 0)
        snprintf(status, sizeof(status),
                 "%d %s \xc2\xb7 sem mudan\xc3\xa7" "a%s \xc2\xb7 %s",
                 checked, checked == 1 ? "jogo" : "jogos",
                 skipped_text, when);
    else
        snprintf(status, sizeof(status),
                 "%d %s \xc2\xb7 %d %s%s \xc2\xb7 %s",
                 checked, checked == 1 ? "jogo" : "jogos",
                 created, created == 1 ? "novo" : "novos",
                 skipped_text, when);
    cloud_auto_set_status(status);
    cloud_auto_log("done: checked=%d created=%d unchanged=%d skipped=%d",
                   checked, created, unchanged, skipped);
    g_cloud_auto_running = 0;
    g_cloud_auto_done = 1;
    cloud_sync_kick();   // stage 4: send new backups to the cloud
    __sync_fetch_and_sub(&g_busy, 1);
    for (int s = 0; s < CLOUD_AUTO_PERIOD_SECS; s += 5) sleep(5);
    }
    return NULL;
}

// Called once from main after the panel is up; runs detached so startup
// and the notification are never delayed. g_busy keeps Stop payload
// waiting for the pass instead of killing it mid-copy.
static void cloud_auto_start(void) {
    if (g_cloud_auto_started) return;
    g_cloud_auto_started = 1;
    pthread_t t; pthread_attr_t a;
    pthread_attr_init(&a); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&a, 2 * 1024 * 1024);
    if (pthread_create(&t, &a, cloud_auto_thread, NULL) != 0) {
        g_cloud_auto_done = 1;
cloud_auto_set_status(tr4("Backup autom\xc3\xa1tico n\xc3\xa3o iniciou","Automatic backup did not start","La copia autom\xc3\xa1tica no se inici\xc3\xb3","لم يبدأ النسخ الاحتياطي التلقائي"));
    }
    pthread_attr_destroy(&a);
}
