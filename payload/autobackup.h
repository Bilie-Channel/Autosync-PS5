// Autosync Trophies v0.2 — automatic backup on activation.
// Every time the payload starts, a background thread backs up every
// trophy set of every profile, but only creates a new dated backup
// (yyyyMMdd-HHmmss, the existing convention) when the set's state files
// actually changed since the last automatic backup. "original" and
// "auto" are never touched. Included from webpanel.h after tm_save;
// depends only on tm_files/tm_flat/tm_bakdir/tm_save/tm_db_busy,
// trophy_npwr_ok and file_exists, so the logic can be host-tested.

#ifndef TM_HOME
#define TM_HOME "/user/home"
#endif
#define CLOUD_AUTO_DIR   TM_ROOT "/cloud"
#define CLOUD_AUTO_STATE CLOUD_AUTO_DIR "/auto_state.txt"
#define CLOUD_AUTO_LOG   TM_ROOT "/logs/autobackup.log"

static pthread_mutex_t g_cloud_auto_mtx = PTHREAD_MUTEX_INITIALIZER;
static char g_cloud_auto_status[320] =
    "Backup autom\xc3\xa1tico na ativa\xc3\xa7\xc3\xa3o: aguardando a primeira rodada...";
static volatile int g_cloud_auto_started = 0;
static volatile int g_cloud_auto_running = 0;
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
// file contributes a marker). tracker.db is deliberately excluded: it is
// the whole profile database, so including it would mark every set as
// changed whenever any other game changed. Returns files present.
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
// exactly this state, its name is returned so no duplicate is created —
// this is what keeps the first activation from re-backing-up everything
// that was already backed up by hand.
static int cloud_auto_existing(const char *uid, const char *npwr, int ps4,
                               uint64_t hash, char *name_out, size_t name_sz) {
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
        if (cloud_auto_hash(uid, npwr, ps4, name, &bh) > 0 && bh == hash) {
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
        uint64_t hash;
        if (cloud_auto_hash(uid, npwr, ps4, NULL, &hash) == 0) continue;   // no data yet
        (*checked)++;
        cloud_auto_entry_t *e = cloud_auto_find(uid, npwr, ps4);
        if (e && e->hash == hash) {
            char dir[PATH_MAX]; struct stat st;
            tm_bakdir(dir, sizeof(dir), npwr, uid, e->name);
            if (stat(dir, &st) == 0) { (*unchanged)++; continue; }
            // recorded backup was deleted: fall through and recreate it
        }
        char existing[32];
        if (cloud_auto_existing(uid, npwr, ps4, hash, existing, sizeof(existing))) {
            cloud_auto_record(uid, npwr, ps4, hash, existing);
            (*unchanged)++;
            continue;
        }
        // tm_save copies tracker.db too; wait briefly for the console
        // database instead of failing the set outright.
        for (int t = 0; t < 10 && tm_db_busy(uid); t++) usleep(500000);
        if (tm_db_busy(uid)) {
            (*skipped)++;
            cloud_auto_log("skip %s %s ps4=%d: tracker db busy", uid, npwr, ps4);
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
            // Re-hash after saving: the state may have moved while
            // copying, and the manifest must describe what was saved.
            uint64_t saved;
            if (cloud_auto_hash(uid, npwr, ps4, name, &saved) > 0) hash = saved;
            cloud_auto_record(uid, npwr, ps4, hash, name);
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
    __sync_fetch_and_add(&g_busy, 1);
    g_cloud_auto_running = 1;
    cloud_auto_set_status("Backup autom\xc3\xa1tico na ativa\xc3\xa7\xc3\xa3o: rodando...");
    int checked, unchanged, skipped;
    int created = cloud_auto_run(&checked, &unchanged, &skipped);
    char when[16], status[320];
    time_t now = time(NULL); struct tm tmv;
    localtime_r(&now, &tmv); strftime(when, sizeof(when), "%H:%M", &tmv);
    char checked_text[64], created_text[64], unchanged_text[64];
    char skipped_text[96] = "";
    if (checked == 0)
        snprintf(checked_text, sizeof(checked_text), "nenhum jogo verificado");
    else if (checked == 1)
        snprintf(checked_text, sizeof(checked_text), "1 jogo verificado");
    else
        snprintf(checked_text, sizeof(checked_text), "%d jogos verificados", checked);
    if (created == 0)
        snprintf(created_text, sizeof(created_text), "nenhum backup novo");
    else if (created == 1)
        snprintf(created_text, sizeof(created_text), "1 backup novo");
    else
        snprintf(created_text, sizeof(created_text), "%d backups novos", created);
    if (checked > 1 && unchanged == checked)
        snprintf(unchanged_text, sizeof(unchanged_text),
                 "todos sem mudan\xc3\xa7" "a");
    else if (unchanged == 0)
        snprintf(unchanged_text, sizeof(unchanged_text),
                 "nenhum sem mudan\xc3\xa7" "a");
    else
        snprintf(unchanged_text, sizeof(unchanged_text),
                 "%d sem mudan\xc3\xa7" "a", unchanged);
    if (skipped == 1)
        snprintf(skipped_text, sizeof(skipped_text),
                 "; 1 foi pulado (veja logs/autobackup.log)");
    else if (skipped > 1)
        snprintf(skipped_text, sizeof(skipped_text),
                 "; %d foram pulados (veja logs/autobackup.log)", skipped);
    snprintf(status, sizeof(status),
             "Backup autom\xc3\xa1tico na ativa\xc3\xa7\xc3\xa3o: %s, %s, %s%s "
             "\xc2\xb7 %s",
             checked_text, created_text, unchanged_text, skipped_text, when);
    cloud_auto_set_status(status);
    cloud_auto_log("done: checked=%d created=%d unchanged=%d skipped=%d",
                   checked, created, unchanged, skipped);
    g_cloud_auto_running = 0;
    cloud_sync_kick();   // stage 4: send new backups to the cloud
    __sync_fetch_and_sub(&g_busy, 1);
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
    if (pthread_create(&t, &a, cloud_auto_thread, NULL) != 0)
        cloud_auto_set_status("Backup autom\xc3\xa1tico na ativa\xc3\xa7\xc3\xa3o: "
                              "n\xc3\xa3o conseguiu iniciar");
    pthread_attr_destroy(&a);
}
