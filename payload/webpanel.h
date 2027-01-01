// Trophy Manager web panel: the page and the few endpoints it needs.
// Game data goes through the same command handlers the desktop app uses
// (web_exec); only file and database work is done here.

#define TM_ROOT "/data/trophy_manager"
#define TM_DB   "trophy_ui/trophy_tracker.db"
#define TM_MAX  (48u << 20)

#include "cloud.h"   // Autosync PS5: /cloudtest HTTPS probe

static void web_urldecode(char *s) {
    char *r = s, *w = s;
    while (*r) {
        if (*r == '%' && isxdigit((unsigned char)r[1]) && isxdigit((unsigned char)r[2])) {
            char h[3] = { r[1], r[2], 0 };
            *w++ = (char)strtol(h, NULL, 16); r += 3;
        } else { *w++ = (*r == '+') ? ' ' : *r; r++; }
    }
    *w = 0;
}

static size_t web_json_escape(uint8_t *out, size_t cap, const char *s) {
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p && o + 8 < cap; p++) {
        if (*p == '"' || *p == '\\') { out[o++] = '\\'; out[o++] = *p; }
        else if (*p < 0x20) o += snprintf((char *)out + o, cap - o, "\\u%04x", *p);
        else out[o++] = *p;
    }
    return o;
}

// The state files of one set, relative to /user/home/<uid>/.
static int tm_files(const char *npwr, int ps4, char out[4][128]) {
    static const char *const p5[] = { "np_uds/nobackup/stats/%s/stats.dat",
        "np_uds/nobackup/data/%s/events.dat", "np_uds/nobackup/events/%s/events.dat",
        "trophy2/nobackup/data/%s/TRPTITLE.DAT" };
    static const char *const p4[] = { "trophy/data/%s/trophy.img", "trophy/data/%s/sealedkey" };
    int n = ps4 ? 2 : 4;
    for (int i = 0; i < n; i++) snprintf(out[i], 128, ps4 ? p4[i] : p5[i], npwr);
    return n;
}

static void tm_flat(char *out, size_t sz, const char *rel) {
    snprintf(out, sz, "%s", rel);
    for (char *p = out; *p; p++) if (*p == '/') *p = '_';
}

// The account id named in any of the profile's PS5 trophy files, as hex.
static int tm_account(const char *uid, char out[17]) {
    char base[PATH_MAX], path[PATH_MAX]; uint8_t id[8]; int found = 0;
    snprintf(base, sizeof(base), "/user/home/%s/trophy2/nobackup/data", uid);
    DIR *d = opendir(base); if (!d) return 0;
    struct dirent *e;
    while (!found && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        snprintf(path, sizeof(path), "%s/%s/TRPTITLE.DAT", base, e->d_name);
        FILE *in = fopen(path, "rb"); if (!in) continue;
        found = fseek(in, 0x200, SEEK_SET) == 0 && fread(id, 1, 8, in) == 8;
        fclose(in);
    }
    closedir(d);
    for (int i = 0; found && i < 8; i++) snprintf(out + i * 2, 3, "%02x", id[i]);
    return found;
}

// Creates the folders above a backup folder; only used when something is saved.
static void tm_mkparent(const char *dir) {
    char p[PATH_MAX];
    mkdir(TM_ROOT, 0755);
    mkdir(TM_ROOT "/backups", 0700);
    snprintf(p, sizeof(p), "%s", dir);
    char *s = strrchr(p, '/'); if (s) *s = 0;
    mkdir(p, 0700);
}

static void tm_rmparent(const char *dir) {   // only removes it when empty
    char p[PATH_MAX];
    snprintf(p, sizeof(p), "%s", dir);
    char *s = strrchr(p, '/'); if (s) *s = 0;
    rmdir(p);
}

// backups/<game>_<account>_<profile>; folders made by older versions get the account added
static void tm_bakdir(char *out, size_t sz, const char *npwr, const char *uid, const char *name) {
    char acc[17] = "", old[PATH_MAX] = "";
    if (tm_account(uid, acc)) snprintf(out, sz, TM_ROOT "/backups/%s_%s_%s", npwr, acc, uid);
    else snprintf(out, sz, TM_ROOT "/backups/%s_%s", npwr, uid);
    struct stat st;
    DIR *d = stat(out, &st) != 0 ? opendir(TM_ROOT "/backups") : NULL;
    if (d) {
        struct dirent *e; size_t n = strlen(npwr), u = strlen(uid);
        while ((e = readdir(d))) {
            size_t l = strlen(e->d_name);
            if (l > n + u && !strncmp(e->d_name, npwr, n) && e->d_name[n] == '_' && !strcmp(e->d_name + l - u, uid)) {
                snprintf(old, sizeof(old), TM_ROOT "/backups/%s", e->d_name);
                break;
            }
        }
        closedir(d);
    }
    if (old[0] && (!acc[0] || rename(old, out) != 0)) snprintf(out, sz, "%s", old);
    if (name) { size_t l = strlen(out); snprintf(out + l, sz - l, "/%s", name); }
}

// Copy over dst, keeping dst's owner (or its folder's when dst is new).
static int tm_put(const char *src, const char *dst) {
    struct stat st; char dir[PATH_MAX];
    int had = stat(dst, &st) == 0;
    if (!had) {
        snprintf(dir, sizeof(dir), "%s", dst);
        char *s = strrchr(dir, '/'); if (s) *s = 0;
        if (stat(dir, &st) != 0) { mkdir(dir, 0700); if (stat(dir, &st) != 0) return -1; }
    }
    if (trophy_copy(src, dst) != 0) return -1;
    if (chown(dst, st.st_uid, st.st_gid) != 0) { /* best effort */ }
    chmod(dst, had ? (st.st_mode & 0777) : 0600);
    return 0;
}

static int tm_db_busy(const char *uid) {
    char j[PATH_MAX];
    snprintf(j, sizeof(j), "/user/home/%s/" TM_DB "-journal", uid);
    return file_exists(j);
}

// Copies the current state into a backup folder. Returns files copied, -1 on error.
static int tm_save_inner(const char *npwr, const char *uid, int ps4, const char *name) {
    char dir[PATH_MAX], part[PATH_MAX], src[PATH_MAX], dst[PATH_MAX], flat[128], f[4][128];
    struct stat st;
    tm_bakdir(dir, sizeof(dir), npwr, uid, name);
    if (!strcmp(name, "original") && stat(dir, &st) == 0) return 1;   // never overwritten
    tm_bakdir(part, sizeof(part), npwr, uid, ".part");
    int n = tm_files(npwr, ps4, f), copied = 0;
    tm_mkparent(part);
    mkdir(part, 0700);
    for (int i = 0; i < n; i++) { tm_flat(flat, sizeof(flat), f[i]);
        snprintf(dst, sizeof(dst), "%s/%s", part, flat); unlink(dst); }
    snprintf(dst, sizeof(dst), "%s/tracker.db", part); unlink(dst);
    for (int i = 0; i < n; i++) {
        snprintf(src, sizeof(src), "/user/home/%s/%s", uid, f[i]);
        if (stat(src, &st) != 0) continue;
        tm_flat(flat, sizeof(flat), f[i]);
        snprintf(dst, sizeof(dst), "%s/%s", part, flat);
        if (trophy_copy(src, dst) != 0) return -1;
        copied++;
    }
    if (!copied) { rmdir(part); tm_rmparent(part); return 0; }
    snprintf(src, sizeof(src), "/user/home/%s/" TM_DB, uid);
    snprintf(dst, sizeof(dst), "%s/tracker.db", part);
    if (file_exists(src) && (tm_db_busy(uid) || trophy_copy(src, dst) != 0)) return -1;
    if (stat(dir, &st) == 0) {   // replace an earlier copy of the same name
        for (int i = 0; i < n; i++) { tm_flat(flat, sizeof(flat), f[i]);
            snprintf(dst, sizeof(dst), "%s/%s", dir, flat); unlink(dst); }
        snprintf(dst, sizeof(dst), "%s/tracker.db", dir); unlink(dst);
        rmdir(dir);
    }
    return rename(part, dir) == 0 ? copied : -1;
}

// Serialized: panel handlers, the unlock path and the v0.2 auto-backup
// thread all save through here and share each set's .part folder.
static int tm_save(const char *npwr, const char *uid, int ps4, const char *name) {
    pthread_mutex_lock(&g_tm_save_mtx);
    int r = tm_save_inner(npwr, uid, ps4, name);
    pthread_mutex_unlock(&g_tm_save_mtx);
    return r;
}

// The automatic backup, taken once. 1 = there is one, 0 = nothing to save, -1 = failed.
static int tm_save_auto(const char *npwr, const char *uid) {
    char dir[PATH_MAX]; struct stat st;
    tm_bakdir(dir, sizeof(dir), npwr, uid, "auto");
    if (stat(dir, &st) == 0) return 1;
    int r = tm_save(npwr, uid, 0, "auto");
    return r > 0 ? 1 : r;
}

#include "autobackup.h"   // v0.2: backup automatico na ativacao
#include "cloudlogin.h"   // v0.5: login QR Google
#include "cloudupload.h"  // v0.6: upload dos backups p/ Drive
#include "savebackup.h"   // v1.2.5-test: saves portateis + automatico (separado)

// Puts one game's row back from a backup database, or zeroes it (bak == NULL).
static int tm_row(const char *uid, const char *npwr, int ps4, const char *bak) {
    char db[PATH_MAX], tmp[PATH_MAX], key[48];
    snprintf(db, sizeof(db), "/user/home/%s/" TM_DB, uid);
    if (!file_exists(db)) return 0;
    if (tm_db_busy(uid)) return -1;
    mkdir(TM_ROOT, 0755);
    snprintf(tmp, sizeof(tmp), TM_ROOT "/tracker.work");
    if (trophy_copy(db, tmp) != 0) return -1;
    snprintf(key, sizeof(key), "%s:%s", ps4 ? "10" : "20", npwr);
    sqlite3 *h = NULL; int ok = sqlite3_open(tmp, &h) == SQLITE_OK;
    char *sql = NULL;
    if (ok && bak) {
        sql = sqlite3_mprintf("ATTACH %Q AS bak; INSERT OR REPLACE INTO title_records "
                              "SELECT * FROM bak.title_records WHERE titleid=%Q", bak, key);
    } else if (ok) {
        sql = sqlite3_mprintf("UPDATE title_records SET unlocked_platinum_num=0, unlocked_gold_num=0, "
                              "unlocked_silver_num=0, unlocked_bronze_num=0, progress=0 WHERE titleid=%Q", key);
    }
    ok = ok && sql && sqlite3_exec(h, sql, 0, 0, 0) == SQLITE_OK;
    sqlite3_free(sql);
    if (h) sqlite3_close(h);
    if (ok) ok = tm_put(tmp, db) == 0;
    unlink(tmp);
    return ok ? 0 : -1;
}

// PS5 trophy files name their owner (account id, profile id) once and are
// protected by a SHA-256 after every 0x400 bytes, so another account's files
// can be re-signed for this one.
static int tm_ids(const char *dir, char f[4][128], int n, int flatten, uint8_t ids[12]) {
    for (int i = 0; i < n; i++) {
        const char *base = strrchr(f[i], '/'); base = base ? base + 1 : f[i];
        long off = !strcmp(base, "TRPTITLE.DAT") ? 0x200 : !strcmp(base, "stats.dat") ? 0x50 : -1;
        if (off < 0) continue;
        char path[PATH_MAX], flat[128];
        if (flatten) tm_flat(flat, sizeof(flat), f[i]);
        snprintf(path, sizeof(path), "%s/%s", dir, flatten ? flat : f[i]);
        FILE *in = fopen(path, "rb"); if (!in) continue;
        int ok = fseek(in, off, SEEK_SET) == 0 && fread(ids, 1, 12, in) == 12;
        fclose(in);
        if (ok) return 1;
    }
    return 0;
}

// Returns 0 when dst holds src with `from` replaced by `to`.
static int tm_resign(const char *src, const char *dst, const uint8_t from[12], const uint8_t to[12]) {
    FILE *in = fopen(src, "rb"); if (!in) return -1;
    uint8_t *d = malloc(4 * 1024 * 1024);
    size_t len = d ? fread(d, 1, 4 * 1024 * 1024, in) : 0;
    int whole = d && feof(in);
    fclose(in);
    if (!whole) { free(d); return -1; }
    for (size_t o = 0x40; o + 0x420 <= len; o += 0x420) {
        uint8_t hash[32]; int hit = 0;
        for (size_t i = o; i + 12 <= o + 0x400; i++) {
            if (memcmp(d + i, from, 12)) continue;
            if (!hit) { tm_sha256(d + o, 0x400, hash); if (memcmp(hash, d + o + 0x400, 32)) { free(d); return -1; } }
            memcpy(d + i, to, 12); hit = 1;
        }
        if (hit) tm_sha256(d + o, 0x400, d + o + 0x400);
    }
    FILE *out = fopen(dst, "wb");
    int ok = out && fwrite(d, 1, len, out) == len;
    if (out && fclose(out)) ok = 0;
    free(d);
    return ok ? 0 : -1;
}

// A PS4 image names its owner (account id, profile id) once in each of its two
// files. Another profile's trophies are copied into this profile's own image.
#define TM_XFER TM_ROOT "/xfer"
static long tm_owner_at(const uint8_t *d, long len, uint32_t user) {
    for (long o = 8; o + 8 <= len; o++)
        if (trp_u32be(d + o) == user && !trp_u32be(d + o + 4)) return o - 8;
    return -1;
}
static long tm_slurp(const char *path, uint8_t *d, long max) {
    FILE *f = fopen(path, "rb"); if (!f) return -1;
    long n = (long)fread(d, 1, max, f);
    int whole = feof(f);
    fclose(f);
    return whole ? n : -1;
}
static int tm_open_copy(const char *img, const char *key) {   // mounts TM_XFER/trophy.img
    if (copy_file(img, TM_XFER "/trophy.img") || copy_file(key, TM_XFER "/trophy.img.bin")) return -1;
    return save_mount_internal(TM_XFER "/trophy.img") ? -1 : 0;
}

static const char *tm_xfer4(const char *npwr, const char *uid, const char *dir) {
    static const char *const names[2] = { "TRPTITLE.DAT", "TRPTRANS.DAT" };
    static uint8_t src[2][1 << 17], dst[2][1 << 17];
    long slen[2], dlen[2], at[2];
    char img[PATH_MAX], key[PATH_MAX], bimg[PATH_MAX], bkey[PATH_MAX], p[PATH_MAX], flat[128], rel[128];
    const char *err = NULL;
    snprintf(img, sizeof(img), "/user/home/%s/trophy/data/%s/trophy.img", uid, npwr);
    snprintf(key, sizeof(key), "/user/home/%s/trophy/data/%s/sealedkey", uid, npwr);
    snprintf(rel, sizeof(rel), "trophy/data/%s/trophy.img", npwr);
    tm_flat(flat, sizeof(flat), rel); snprintf(bimg, sizeof(bimg), "%s/%s", dir, flat);
    snprintf(rel, sizeof(rel), "trophy/data/%s/sealedkey", npwr);
    tm_flat(flat, sizeof(flat), rel); snprintf(bkey, sizeof(bkey), "%s/%s", dir, flat);
    if (!file_exists(img) || !file_exists(key)) return "abra o jogo uma vez neste perfil e depois importe";
    mkdir(TM_XFER, 0700);
    pthread_mutex_lock(&g_save_mtx);

    // read the backup
    if (tm_open_copy(bimg, bkey)) err = "the backup's trophy image could not be opened";
    else {
        for (int i = 0; i < 2; i++) {
            snprintf(p, sizeof(p), "%s/%s", SAVE_MNT, names[i]);
            slen[i] = tm_slurp(p, src[i], sizeof(src[i]));
        }
        if (save_umount_internal(1)) err = "the image could not be closed, restart the console";
    }
    // edit a copy of this profile's image, keeping its own ids
    if (!err && tm_open_copy(img, key)) err = "this profile's trophy image could not be opened";
    else if (!err) {
        uint32_t user = (uint32_t)strtoul(uid, NULL, 16);
        for (int i = 0; i < 2 && !err; i++) {
            snprintf(p, sizeof(p), "%s/%s", SAVE_MNT, names[i]);
            dlen[i] = tm_slurp(p, dst[i], sizeof(dst[i]));
            at[i] = dlen[i] > 0 ? tm_owner_at(dst[i], dlen[i], user) : -1;
            if (at[i] < 0 || slen[i] != dlen[i] || trp_u32be(src[i] + at[i] + 12))
                err = "trophy files not as expected, nothing changed";
        }
        for (int i = 0; i < 2 && !err; i++) {
            memcpy(src[i] + at[i], dst[i] + at[i], 12);
            snprintf(p, sizeof(p), "%s/%s", SAVE_MNT, names[i]);
            FILE *f = fopen(p, "r+b");
            int ok = f && fwrite(src[i], 1, slen[i], f) == (size_t)slen[i];
            if (f && fclose(f)) ok = 0;
            if (!ok) err = "the image could not be edited, nothing changed";
        }
        if (save_umount_internal(err != NULL) && !err) err = "the image could not be re-sealed, nothing changed";
    }
    // reopen the result before it replaces the real one
    if (!err) {
        if (save_mount_internal(TM_XFER "/trophy.img")) err = "the new image did not reopen, nothing changed";
        else {
            for (int i = 0; i < 2; i++) {
                snprintf(p, sizeof(p), "%s/%s", SAVE_MNT, names[i]);
                if (tm_slurp(p, dst[i], sizeof(dst[i])) != slen[i] || memcmp(dst[i], src[i], slen[i]))
                    err = "the new image did not match, nothing changed";
            }
            if (save_umount_internal(1) && !err) err = "the image could not be closed, restart the console";
        }
    }
    if (!err && tm_put(TM_XFER "/trophy.img", img)) err = "um arquivo não pôde ser gravado";
    if (!g_save_mounted) { unlink(TM_XFER "/trophy.img"); unlink(TM_XFER "/trophy.img.bin"); }
    pthread_mutex_unlock(&g_save_mtx);
    return err;
}

static const char *tm_restore(const char *npwr, const char *uid, int ps4, const char *name) {
    char dir[PATH_MAX], src[PATH_MAX], dst[PATH_MAX], flat[128], f[4][128];
    tm_bakdir(dir, sizeof(dir), npwr, uid, name);
    int n = tm_files(npwr, ps4, f), have = 0;
    for (int i = 0; i < n; i++) { tm_flat(flat, sizeof(flat), f[i]);
        snprintf(src, sizeof(src), "%s/%s", dir, flat); have += file_exists(src); }
    if (!have) return "esse backup não tem arquivos de troféus";   // would delete everything
    if (tm_save(npwr, uid, ps4, "original") < 0) return "não foi possível guardar o estado original";
    // a backup from another profile or account is re-signed for this one
    uint8_t from[12], to[12]; int resign = 0;
    if (!ps4 && tm_ids(dir, f, n, 1, from)) {
        char home[PATH_MAX];
        snprintf(home, sizeof(home), "/user/home/%s", uid);
        if (tm_ids(home, f, n, 0, to)) resign = memcmp(from, to, 12) != 0;
        else if ((uint32_t)strtoul(uid, NULL, 16) != ((uint32_t)from[8] << 24 | from[9] << 16 | from[10] << 8 | from[11]))
            return "abra o jogo uma vez neste perfil e depois importe";
    }
    // a PS4 backup made with another profile's key is copied into this image
    int cross = 0;
    if (ps4 && have == n) {
        tm_flat(flat, sizeof(flat), f[1]);
        snprintf(src, sizeof(src), "%s/%s", dir, flat);
        snprintf(dst, sizeof(dst), "/user/home/%s/%s", uid, f[1]);
        uint8_t a[256], b[256]; long la = tm_slurp(src, a, sizeof(a)), lb = tm_slurp(dst, b, sizeof(b));
        if (lb < 0 && !strcmp(name, "import")) return "abra o jogo uma vez neste perfil e depois importe";
        cross = lb >= 0 && (la != lb || memcmp(a, b, la));
    }
    if (cross) { const char *e = tm_xfer4(npwr, uid, dir); if (e) return e; }
    for (int i = 0; !cross && i < n; i++) {
        tm_flat(flat, sizeof(flat), f[i]);
        snprintf(src, sizeof(src), "%s/%s", dir, flat);
        snprintf(dst, sizeof(dst), "/user/home/%s/%s", uid, f[i]);
        if (!file_exists(src)) { unlink(dst); continue; }
        if (resign) {
            char signed_[PATH_MAX];
            snprintf(signed_, sizeof(signed_), "%s/resigned", dir);
            if (tm_resign(src, signed_, from, to) != 0) return "um arquivo não pôde ser reassinado";
            int bad = tm_put(signed_, dst); unlink(signed_);
            if (bad) return "um arquivo não pôde ser gravado";
        } else if (tm_put(src, dst) != 0) return "um arquivo não pôde ser gravado";
    }
    snprintf(src, sizeof(src), "%s/tracker.db", dir);
    if (file_exists(src) && tm_row(uid, npwr, ps4, src) != 0) return "arquivos restaurados, mas a contagem do console não foi gravada";
    return NULL;
}

// Every saved backup on the console, one per line: game|profile|account|backup|ps4|name
static size_t tm_all_backups(char *out, size_t cap) {
    size_t o = 0; struct dirent *g, *b;
    DIR *d = opendir(TM_ROOT "/backups");
    while (d && (g = readdir(d))) {
        size_t l = strlen(g->d_name);
        if (l < 21 || strncmp(g->d_name, "NPWR", 4)) continue;
        char npwr[13], acc[17] = "", gdir[PATH_MAX], p[PATH_MAX];
        const char *uid = g->d_name + l - 8;
        snprintf(npwr, sizeof(npwr), "%.12s", g->d_name);
        if (l == 38) snprintf(acc, sizeof(acc), "%.16s", g->d_name + 13);
        snprintf(gdir, sizeof(gdir), TM_ROOT "/backups/%s", g->d_name);
        DIR *bd = opendir(gdir);
        while (bd && (b = readdir(bd)) && o + 600 < cap) {
            if (b->d_name[0] == '.' || !strcmp(b->d_name, "import") || !strcmp(b->d_name, "export")) continue;
            snprintf(p, sizeof(p), "%s/%s/trophy_data_%s_trophy.img", gdir, b->d_name, npwr);
            int ps4 = file_exists(p);
            char name[200] = "";
            snprintf(p, sizeof(p), "%s/%s/tracker.db", gdir, b->d_name);
            sqlite3 *h = NULL; sqlite3_stmt *st = NULL;
            if (file_exists(p) && sqlite3_open_v2(p, &h, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK &&
                sqlite3_prepare_v2(h, "SELECT name FROM titles WHERE titleid=?", -1, &st, NULL) == SQLITE_OK) {
                char key[48]; snprintf(key, sizeof(key), "%s:%s", ps4 ? "10" : "20", npwr);
                sqlite3_bind_text(st, 1, key, -1, SQLITE_TRANSIENT);
                if (sqlite3_step(st) == SQLITE_ROW && sqlite3_column_text(st, 0))
                    snprintf(name, sizeof(name), "%s", (const char *)sqlite3_column_text(st, 0));
            }
            sqlite3_finalize(st);
            if (h) sqlite3_close(h);
            for (char *c = name; *c; c++) if (*c == '|' || *c == '\n' || *c == '\r') *c = ' ';
            // v0.7.1.1: campo extra opcional com o mtime mais recente dos
            // arquivos do backup (o painel usa para escolher o mais novo
            // no "Restaurar todos"; parsers antigos ignoram o campo).
            long mt = 0;
            snprintf(p, sizeof(p), "%s/%s", gdir, b->d_name);
            DIR *fd = opendir(p); struct dirent *fe;
            while (fd && (fe = readdir(fd))) {
                if (fe->d_name[0] == '.') continue;
                char fp[PATH_MAX]; struct stat fst;
                snprintf(fp, sizeof(fp), "%s/%s/%s", gdir, b->d_name, fe->d_name);
                if (!stat(fp, &fst) && (long)fst.st_mtime > mt) mt = (long)fst.st_mtime;
            }
            if (fd) closedir(fd);
            o += snprintf(out + o, cap - o, "%s|%s|%s|%s|%d|%s|%ld\n", npwr, uid, acc, b->d_name, ps4, name, mt);
        }
        if (bd) closedir(bd);
    }
    if (d) closedir(d);
    return o;
}



#define TM_ADD(...) do { if (o < cap - 1024) o += snprintf((char *)b + o, cap - o, __VA_ARGS__); } while (0)
#define TM_STR(s) do { TM_ADD("\""); if (o < cap - 1024) o += web_json_escape(b + o, cap - o - 16, (s)); TM_ADD("\""); } while (0)

// The installed PS4 game that uses a trophy set, by its own title.
static void tm_ps4_name(const char *npwr, char *out, size_t sz) {
    snprintf(out, sz, "%s", npwr);
    DIR *d = opendir("/system_data/priv/appmeta"); if (!d) return;
    struct dirent *e; uint8_t bin[8192]; char path[PATH_MAX];
    while ((e = readdir(d))) {
        if (strncmp(e->d_name, "CUSA", 4)) continue;
        snprintf(path, sizeof(path), "/system_data/priv/appmeta/%s/npbind.dat", e->d_name);
        FILE *f = fopen(path, "rb"); if (!f) continue;
        size_t n = fread(bin, 1, sizeof(bin), f); fclose(f);
        int found = 0;
        for (size_t i = 0; i + 12 <= n && !found; i++) found = !memcmp(bin + i, npwr, 12);
        if (!found) continue;
        snprintf(path, sizeof(path), "/system_data/priv/appmeta/%s/param.sfo", e->d_name);
        f = fopen(path, "rb"); if (!f) continue;
        n = fread(bin, 1, sizeof(bin), f); fclose(f);
        if (n < 20 || memcmp(bin, "\0PSF", 4)) continue;
        uint32_t keys, data, count;
        memcpy(&keys, bin + 8, 4); memcpy(&data, bin + 12, 4); memcpy(&count, bin + 16, 4);
        for (uint32_t i = 0; i < count && 20 + (i + 1) * 16 <= n; i++) {
            const uint8_t *x = bin + 20 + i * 16;
            uint16_t key; uint32_t len, off;
            memcpy(&key, x, 2); memcpy(&len, x + 4, 4); memcpy(&off, x + 12, 4);
            if ((size_t)keys + key + 6 > n || (size_t)data + off + len > n) continue;
            if (memcmp(bin + keys + key, "TITLE", 6)) continue;
            snprintf(out, sz, "%.*s", (int)len, (const char *)bin + data + off);
        }
        break;
    }
    closedir(d);
}

// Profiles, console records and installed games, as JSON.
static size_t tm_records(uint8_t *b, size_t cap) {
    size_t o = 0; int first = 1;
    TM_ADD("{\"users\":[");
    DIR *home = opendir("/user/home"); struct dirent *e;
    while (home && (e = readdir(home))) {
        if (e->d_name[0] == '.') continue;
        TM_ADD("%s", first ? "" : ","); TM_STR(e->d_name); first = 0;
    }
    TM_ADD("],\"rows\":["); first = 1;
    if (home) rewinddir(home);
    while (home && (e = readdir(home))) {
        if (e->d_name[0] == '.') continue;
        char db[PATH_MAX];
        snprintf(db, sizeof(db), "/user/home/%s/" TM_DB, e->d_name);
        if (tm_db_busy(e->d_name)) continue;
        sqlite3 *h = NULL; sqlite3_stmt *q = NULL;
        if (sqlite3_open_v2(db, &h, SQLITE_OPEN_READONLY, 0) == SQLITE_OK &&
            sqlite3_prepare_v2(h, "SELECT t.titleid, t.name, t.platinum_num+t.gold_num+t.silver_num+t.bronze_num, "
                "IFNULL(r.unlocked_platinum_num+r.unlocked_gold_num+r.unlocked_silver_num+r.unlocked_bronze_num,0), "
                "r.time_last_update, (SELECT nptitleid FROM id_bindings x WHERE x.titleid=t.titleid) "
                "FROM titles t LEFT JOIN title_records r ON r.titleid=t.titleid", -1, &q, 0) == SQLITE_OK)
            while (sqlite3_step(q) == SQLITE_ROW) {
                const char *c[6];
                for (int i = 0; i < 6; i++) { c[i] = (const char *)sqlite3_column_text(q, i); if (!c[i]) c[i] = ""; }
                TM_ADD("%s{\"u\":", first ? "" : ","); TM_STR(e->d_name); first = 0;
                TM_ADD(",\"key\":"); TM_STR(c[0]); TM_ADD(",\"name\":"); TM_STR(c[1]);
                TM_ADD(",\"total\":%d,\"earned\":%d,\"updated\":", atoi(c[2]), atoi(c[3])); TM_STR(c[4]);
                TM_ADD(",\"title\":"); TM_STR(c[5]); TM_ADD("}");
            }
        sqlite3_finalize(q);
        // PS4 games the console has not put in its database yet (first played since the last boot)
        sqlite3_stmt *has = NULL;
        if (sqlite3_prepare_v2(h, "SELECT 1 FROM titles WHERE titleid=?", -1, &has, 0) != SQLITE_OK) has = NULL;
        char base[PATH_MAX];
        snprintf(base, sizeof(base), "/user/home/%s/trophy/data", e->d_name);
        DIR *td = opendir(base); struct dirent *t;
        while (td && (t = readdir(td))) {
            if (!trophy_npwr_ok(t->d_name)) continue;
            char img[PATH_MAX], key[24], name[256];
            snprintf(img, sizeof(img), "%s/%s/trophy.img", base, t->d_name);
            if (!file_exists(img)) continue;
            snprintf(key, sizeof(key), "10:%s", t->d_name);
            if (has) {
                sqlite3_reset(has);
                sqlite3_bind_text(has, 1, key, -1, SQLITE_TRANSIENT);
                if (sqlite3_step(has) == SQLITE_ROW) continue;
            }
            tm_ps4_name(t->d_name, name, sizeof(name));
            TM_ADD("%s{\"u\":", first ? "" : ","); TM_STR(e->d_name); first = 0;
            TM_ADD(",\"key\":"); TM_STR(key); TM_ADD(",\"name\":"); TM_STR(name);
            TM_ADD(",\"total\":0,\"earned\":0,\"updated\":\"\",\"title\":\"\"}");
        }
        if (td) closedir(td);
        sqlite3_finalize(has); sqlite3_close(h);
    }
    if (home) closedir(home);
    TM_ADD("],\"installed\":{"); first = 1;
    static const char *const roots[] = { "/user/app", "/mnt/ext0/user/app", "/mnt/ext1/user/app" };
    for (int r = 0; r < 3; r++) {
        DIR *d = opendir(roots[r]);
        while (d && (e = readdir(d))) {
            int pp = !strncmp(e->d_name, "PPSA", 4);
            if (strlen(e->d_name) != 9 || (!pp && strncmp(e->d_name, "CUSA", 4))) continue;
            char path[PATH_MAX];
            snprintf(path, sizeof(path), "%s/%s", roots[r], e->d_name);
            DIR *g = opendir(path); struct dirent *x; int n = 0;
            while (g && (x = readdir(g))) if (x->d_name[0] != '.') n++;
            if (g) closedir(g);
            if (!n) continue;   // left over after deleting
            snprintf(path, sizeof(path), "/system_data/priv/appmeta/%s/%s", e->d_name,
                     pp ? "trophy2/npbind.dat" : "npbind.dat");
            // A game can list several trophy sets; their order is the set's label.
            uint8_t bin[4096]; char ids[16][13]; int cnt = 0;
            FILE *fp = fopen(path, "rb");
            size_t sz = fp ? fread(bin, 1, sizeof(bin), fp) : 0;
            if (fp) fclose(fp);
            for (size_t i = 0; i + 12 <= sz && cnt < 16; i++) {
                if (memcmp(bin + i, "NPWR", 4)) continue;
                char id[13]; memcpy(id, bin + i, 12); id[12] = 0;
                if (!trophy_npwr_ok(id)) continue;
                int dup = 0;
                for (int k = 0; k < cnt; k++) dup |= !strcmp(ids[k], id);
                if (dup) continue;
                strcpy(ids[cnt], id);
                TM_ADD("%s\"%s\":[\"%s\",%d]", first ? "" : ",", id, e->d_name, cnt);
                first = 0; cnt++;
            }
        }
        if (d) closedir(d);
    }
    TM_ADD("}}");
    return o;
}

static void tm_reply(int cs, int code, int rtype, const void *body, size_t len, const char *type) {
    char h[256];
    int n = snprintf(h, sizeof(h), "HTTP/1.1 %d X\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                     "X-R: %d\r\nCache-Control: no-store, no-cache, must-revalidate\r\nPragma: no-cache\r\nExpires: 0\r\nConnection: close\r\n\r\n", code, type, len, rtype);
    send_all(cs, h, n);
    if (len) send_all(cs, body, len);
}
static void tm_text(int cs, const char *err) {   // NULL = success
    tm_reply(cs, err ? 409 : 200, 0, err ? err : "ok", err ? strlen(err) : 2, "text/plain");
}

static void tm_arg(const char *q, const char *k, char *out, size_t sz) {
    out[0] = 0;
    for (const char *p = q; p && *p; p = strchr(p, '&'), p = p ? p + 1 : p) {
        size_t kl = strlen(k);
        if (!strncmp(p, k, kl) && p[kl] == '=') {
            size_t n = strcspn(p + kl + 1, "&?");
            if (n >= sz) n = sz - 1;
            memcpy(out, p + kl + 1, n); out[n] = 0; web_urldecode(out); return;
        }
    }
}

#include "webpage.h"

// Every unlock, lock and PS4 read, with its start, so a stuck one shows too.
static void tm_log(const char *cmd, long secs, int type, const char *reply, uint32_t len) {
    FILE *f = fopen(TM_ROOT "/logs/requests.log", "a");
    if (!f) return;
    time_t now = time(NULL); char when[32]; struct tm tmv;
    gmtime_r(&now, &tmv); strftime(when, sizeof(when), "%F %T", &tmv);
    if (type < 0) fprintf(f, "%s UTC start %.80s\n", when, cmd);
    else {
        fprintf(f, "%s UTC end   %.80s (%ld s, type=%d, %u bytes)\n", when, cmd, secs, type, len);
        if (len <= 4000) fprintf(f, "%.*s\n", (int)len, reply);
        else fprintf(f, "%.600s\n...\n%.*s\n", reply, 1500, reply + len - 1500);
    }
    fclose(f);
}


// ---- Icone do jogo p/ a lista de Saves (v1.4.7) ----
// Fontes, nesta ordem: appmeta/sce_sys (interno, externo e USB, com
// variantes icon0_xx), campo de icone do param.json, app.db, meta do
// save (icone que o sistema guarda por perfil), cache nosso e, por
// fim, o icon0 do conjunto de trofeus (TROPHY.UCP via npbind.dat).
// Placeholder no painel so quando nada disso existe; o miss vai para
// logs/icon-misses.log uma vez por title id e sessao.
static pthread_mutex_t g_icon_mtx = PTHREAD_MUTEX_INITIALIZER;
static int tm_icon_load(const char *path, uint8_t **out, size_t *out_len) {
    *out = NULL; *out_len = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 8 || n > 4 * 1024 * 1024) { fclose(f); return 0; }
    uint8_t *buf = malloc((size_t)n);
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) {
        free(buf); fclose(f); return 0;
    }
    fclose(f);
    static const uint8_t png_magic[8] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };
    if (memcmp(buf, png_magic, 8)) { free(buf); return 0; }
    *out = buf; *out_len = (size_t)n;
    return 1;
}
// Melhor icon0*.png de um diretorio: icon0.png, pt-BR, en-US, 1o que houver.
static int tm_icon_scan_dir(const char *dir, uint8_t **out, size_t *out_len) {
    static const char *const pref[] = {
        "icon0.png", "icon0_pt-BR.png", "icon0_en-US.png", NULL
    };
    char path[PATH_MAX];
    for (int i = 0; pref[i]; i++) {
        snprintf(path, sizeof(path), "%s/%s", dir, pref[i]);
        if (tm_icon_load(path, out, out_len)) return 1;
    }
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *e; int found = 0;
    while (!found && (e = readdir(d))) {
        size_t ln = strlen(e->d_name);
        if (strncmp(e->d_name, "icon0", 5) || ln < 9 ||
            strcasecmp(e->d_name + ln - 4, ".png")) continue;
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        found = tm_icon_load(path, out, out_len);
    }
    closedir(d);
    return found;
}
// Icone guardado na meta do save: *_icon0.png por perfil.
static int tm_icon_scan_meta(const char *dir, uint8_t **out, size_t *out_len) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *e; int found = 0; char path[PATH_MAX];
    while (!found && (e = readdir(d))) {
        size_t ln = strlen(e->d_name);
        if (ln < 10 || strcasecmp(e->d_name + ln - 10, "_icon0.png")) continue;
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        found = tm_icon_load(path, out, out_len);
    }
    closedir(d);
    return found;
}
static int tm_icon_from_param_json(const char *dir, const char *tid,
                                   uint8_t **out, size_t *out_len) {
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/param.json", dir);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    static char buf[65536];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    static const char *const keys[] = { "icon", "iconPath", "icon0", "iconUri", NULL };
    for (int i = 0; keys[i]; i++) {
        char val[PATH_MAX] = "";
        if (!cloud_json_string(buf, keys[i], val, sizeof(val)) || !val[0])
            continue;
        if (strstr(val, "..")) continue;
        char cand[PATH_MAX];
        const char *v = val;
        if (!strncmp(v, "file://", 7)) v += 7;
        if (v[0] == '/') snprintf(cand, sizeof(cand), "%s", v);
        else if (strchr(v, '/'))
            snprintf(cand, sizeof(cand), "%s/%s", dir, v);
        else
            snprintf(cand, sizeof(cand), "%s/%s", dir, v);
        if (tm_icon_load(cand, out, out_len)) return 1;
        // Valor pode ser so o nome dentro do appmeta do titulo.
        snprintf(cand, sizeof(cand), "/system_data/priv/appmeta/%s/%s", tid, v);
        if (tm_icon_load(cand, out, out_len)) return 1;
    }
    return 0;
}
static int tm_icon_from_appdb(const char *tid, uint8_t **out, size_t *out_len) {
    static const char *const queries[] = {
        "SELECT val FROM tbl_appinfo WHERE titleId=? AND "
        "(key LIKE '%icon%' OR val LIKE '%.png')",
        "SELECT iconUri FROM tbl_appbrowse WHERE titleId=?",
        "SELECT icon_uri FROM tbl_appbrowse WHERE titleId=?",
        "SELECT val FROM tbl_appinfo WHERE title_id=? AND "
        "(key LIKE '%icon%' OR val LIKE '%.png')",
        NULL
    };
    sqlite3 *h = NULL;
    if (sqlite3_open_v2("/system_data/priv/mms/app.db", &h,
                        SQLITE_OPEN_READONLY, 0) != SQLITE_OK) {
        sqlite3_close(h); return 0;
    }
    int found = 0;
    for (int i = 0; queries[i] && !found; i++) {
        sqlite3_stmt *q = NULL;
        if (sqlite3_prepare_v2(h, queries[i], -1, &q, 0) != SQLITE_OK) continue;
        sqlite3_bind_text(q, 1, tid, -1, SQLITE_TRANSIENT);
        while (!found && sqlite3_step(q) == SQLITE_ROW) {
            const char *val = (const char *)sqlite3_column_text(q, 0);
            if (!val || !strstr(val, ".png") || strstr(val, "..")) continue;
            const char *v = val;
            if (!strncmp(v, "file://", 7)) v += 7;
            char cand[PATH_MAX];
            if (v[0] == '/') snprintf(cand, sizeof(cand), "%s", v);
            else snprintf(cand, sizeof(cand),
                          "/system_data/priv/appmeta/%s/%s", tid, v);
            found = tm_icon_load(cand, out, out_len);
        }
        sqlite3_finalize(q);
    }
    sqlite3_close(h);
    return found;
}
static int tm_icon_from_trophy(const char *tid, uint8_t **out, size_t *out_len) {
    // npbind.dat do titulo -> NPWR(s) -> icon0 do TROPHY.UCP.
    char dirs[16][PATH_MAX]; int nd = 0;
    snprintf(dirs[nd++], PATH_MAX, "/system_data/priv/appmeta/%s/trophy2", tid);
    snprintf(dirs[nd++], PATH_MAX, "/system_data/priv/appmeta/%s", tid);
    snprintf(dirs[nd++], PATH_MAX, "/user/app/%s/sce_sys/trophy2", tid);
    snprintf(dirs[nd++], PATH_MAX, "/mnt/ext0/user/app/%s/sce_sys/trophy2", tid);
    snprintf(dirs[nd++], PATH_MAX, "/mnt/ext1/user/app/%s/sce_sys/trophy2", tid);
    for (int u = 0; u < 4 && nd < 16; u++)
        snprintf(dirs[nd++], PATH_MAX, "/mnt/usb%d/user/app/%s/sce_sys/trophy2", u, tid);
    for (int i = 0; i < nd; i++) {
        char path[PATH_MAX];
        snprintf(path, sizeof(path), "%s/npbind.dat", dirs[i]);
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        uint8_t bin[8192];
        size_t n = fread(bin, 1, sizeof(bin), f);
        fclose(f);
        for (size_t k = 0; k + 12 <= n; k++) {
            if (memcmp(bin + k, "NPWR", 4)) continue;
            char npwr[16];
            memcpy(npwr, bin + k, 12); npwr[12] = 0;
            char ucp[PATH_MAX];
            if (find_trophy_ucp(npwr, tid, ucp, sizeof(ucp)) != 0) continue;
            if (ucp_extract(ucp, "icon0.png", out, out_len) == 0) return 1;
            if (ucp_extract_prefix(ucp, "icon0", out, out_len, NULL, 0) == 0)
                return 1;
        }
    }
    return 0;
}
static void tm_icon_log_miss(const char *tid) {
    static char logged[256][10]; static int nlogged = 0;
    pthread_mutex_lock(&g_icon_mtx);
    int seen = 0;
    for (int i = 0; i < nlogged; i++) seen |= !strcmp(logged[i], tid);
    if (!seen && nlogged < 256) {
        snprintf(logged[nlogged++], 10, "%s", tid);
        mkdir(TM_ROOT "/logs", 0755);
        FILE *f = fopen(TM_ROOT "/logs/icon-misses.log", "a");
        if (f) {
            time_t now = time(NULL); char when[32]; struct tm tmv;
            gmtime_r(&now, &tmv);
            strftime(when, sizeof(when), "%F %T", &tmv);
            fprintf(f, "%s UTC icone nao encontrado: %s\n", when, tid);
            fclose(f);
        }
    }
    pthread_mutex_unlock(&g_icon_mtx);
}
static int tm_save_icon(const char *tid, uint8_t **out, size_t *out_len) {
    char dir[PATH_MAX];
    // 1) appmeta / sce_sys: interno, externo, USB (+ variantes).
    static const char *const dir_fmts[] = {
        "/system_data/priv/appmeta/%s",
        "/user/appmeta/%s",
        "/user/app/%s/sce_sys",
        "/mnt/ext0/user/app/%s/sce_sys",
        "/mnt/ext1/user/app/%s/sce_sys",
        "/mnt/ext0/system_data/priv/appmeta/%s",
        NULL
    };
    for (int i = 0; dir_fmts[i]; i++) {
        snprintf(dir, sizeof(dir), dir_fmts[i], tid);
        if (tm_icon_scan_dir(dir, out, out_len)) return 1;
    }
    for (int u = 0; u < 8; u++) {
        snprintf(dir, sizeof(dir), "/mnt/usb%d/user/app/%s/sce_sys", u, tid);
        if (tm_icon_scan_dir(dir, out, out_len)) return 1;
        snprintf(dir, sizeof(dir), "/mnt/usb%d/app/%s/sce_sys", u, tid);
        if (tm_icon_scan_dir(dir, out, out_len)) return 1;
    }
    // 2) Campo de icone do param.json (appmeta e sce_sys).
    for (int i = 0; dir_fmts[i]; i++) {
        snprintf(dir, sizeof(dir), dir_fmts[i], tid);
        if (tm_icon_from_param_json(dir, tid, out, out_len)) return 1;
    }
    // 3) app.db.
    if (tm_icon_from_appdb(tid, out, out_len)) return 1;
    // 4) Meta do save por perfil.
    DIR *home = opendir("/user/home");
    struct dirent *e; int found = 0;
    while (home && !found && (e = readdir(home))) {
        if (e->d_name[0] == '.') continue;
        snprintf(dir, sizeof(dir), "/user/home/%s/savedata_prospero_meta/user/%s",
                 e->d_name, tid);
        found = tm_icon_scan_meta(dir, out, out_len);
        if (!found) {
            snprintf(dir, sizeof(dir), "/user/home/%s/savedata_meta/user/%s",
                     e->d_name, tid);
            found = tm_icon_scan_meta(dir, out, out_len);
        }
    }
    if (home) closedir(home);
    if (found) return 1;
    // 5) Cache nosso (preenchido a cada acerto das outras fontes).
    snprintf(dir, sizeof(dir), TM_ROOT "/icon_cache/%s.png", tid);
    if (tm_icon_load(dir, out, out_len)) return 1;
    // 6) Icone do conjunto de trofeus do mesmo titulo.
    if (tm_icon_from_trophy(tid, out, out_len)) return 1;
    return 0;
}
static void tm_icon_cache_store(const char *tid, const uint8_t *buf, size_t len) {
    mkdir(TM_ROOT "/icon_cache", 0755);
    char path[PATH_MAX];
    snprintf(path, sizeof(path), TM_ROOT "/icon_cache/%s.png", tid);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fwrite(buf, 1, len, f);
    fclose(f);
}

static void web_serve_one(int cs) {
    struct timeval tv = {10, 0};
    setsockopt(cs, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    char req[8192]; int n = 0; char *body = NULL;
    while (n < (int)sizeof(req) - 1 && !body) {
        int r = recv(cs, req + n, sizeof(req) - 1 - n, 0);
        if (r <= 0) { close(cs); return; }
        n += r; req[n] = 0;
        body = strstr(req, "\r\n\r\n");
    }
    if (!body) { close(cs); return; }
    *body = 0; body += 4;
    char method[8] = "", target[1024] = "";
    sscanf(req, "%7s %1023s", method, target);
    if (!strcmp(method, "GET") && !strncmp(target, "/saves/icon", 11)) {
        // Icone do jogo/app p/ a lista de Saves: fontes ampliadas em
        // tm_save_icon (appmeta/sce_sys/USB, param.json, app.db, meta
        // do save, cache, trofeus). Title id validado, sem travessia.
        char tid[16] = "";
        const char *q = strchr(target, '?');
        tm_arg(q ? q + 1 : "", "t", tid, sizeof(tid));
        int ok = strlen(tid) == 9;
        for (int i = 0; ok && i < 4; i++) ok = tid[i] >= 'A' && tid[i] <= 'Z';
        for (int i = 4; ok && i < 9; i++) ok = tid[i] >= '0' && tid[i] <= '9';
        uint8_t *buf = NULL; size_t len = 0;
        if (ok && tm_save_icon(tid, &buf, &len)) {
            tm_icon_cache_store(tid, buf, len);
            tm_reply(cs, 200, 0, buf, len, "image/png");
            free(buf);
        } else {
            if (ok) tm_icon_log_miss(tid);
            tm_reply(cs, 404, 0, "", 0, "image/png");
        }
        close(cs); return;
    }
    if (!strcmp(method, "GET") && (!strcmp(target, "/icon.png") || !strcmp(target, "/favicon.ico"))) {
        tm_reply(cs, 200, 0, g_logo_png, g_logo_png_len, "image/png");
        close(cs); return;
    }
    if (!strcmp(method, "GET")) {   // the page, however the browser asks for it
        tm_reply(cs, 200, 0, g_webui_html, strlen(g_webui_html), "text/html; charset=utf-8");
        close(cs); return;
    }
    // Only this page sends the header, and only by address (no DNS rebinding).
    const char *host = strcasestr(req, "\r\nHost: ");
    if (host) { host += 8; if (strncmp(host, "localhost", 9) &&
        !strchr("\r", host[strspn(host, "0123456789.:")])) { close(cs); return; } }
    if (strcmp(method, "POST") || !strcasestr(req, "\r\nX-TM:")) {
        tm_reply(cs, 404, 0, "", 0, "text/plain"); close(cs); return;
    }
    const char *cl = strcasestr(req, "\r\nContent-Length:");
    size_t len = cl ? strtoul(cl + 17, NULL, 10) : 0;
    if (len > TM_MAX) { close(cs); return; }
    uint8_t *data = malloc(len + 1), *out = malloc(TM_MAX);
    size_t have = (size_t)(req + n - body);
    if (have > len) have = len;
    if (data) memcpy(data, body, have);
    while (data && have < len) {
        ssize_t r = recv(cs, data + have, len - have, 0);
        if (r <= 0) break;
        have += r;
    }
    if (!data || !out || have != len) goto done;
    data[len] = 0;

    char *q = strchr(target, '?'); if (q) *q++ = 0;
    char npwr[24], uid[16], name[32], file[128], ps[4];
    tm_arg(q, "n", npwr, sizeof(npwr)); tm_arg(q, "u", uid, sizeof(uid));
    tm_arg(q, "b", name, sizeof(name)); tm_arg(q, "f", file, sizeof(file));
    tm_arg(q, "p", ps, sizeof(ps));
    int ps4 = ps[0] == '4';

    char choice_buf[16];
    if (!strcmp(target, "/time")) {
        // Relogio do console p/ o painel: epoch + offset local (o
        // navegador do PS5 reporta UTC e erraria os horarios do log).
        char result[192];
        int n = snprintf(result, sizeof(result),
            "{\"epoch\":%ld,\"tz_offset\":%ld,\"version\":\"v" AUTOSYNC_VERSION "\",\"lang\":\"%s\",\"ui_lang\":%d,\"choice\":\"%s\"}",
            (long)time(NULL), cloud_tz_offset(), effective_lang_tag(), ui_lang(),
            (lang_choice(choice_buf, sizeof(choice_buf)), choice_buf));
        tm_reply(cs, 200, 0, result, (size_t)n,
                 "application/json; charset=utf-8");
        goto done;
    }
    if (!strcmp(target, "/language")) {
        char choice[16] = "auto";
        tm_arg(q, "set", choice, sizeof(choice));
        const char *ok[] = {"auto","pt","pt-BR","en","es","fr","de","it","ja","ar",NULL};
        int valid = 0;
        for (int i = 0; ok[i]; i++) if (!strcmp(choice, ok[i])) valid = 1;
        if (valid) {
            mkdir(TM_ROOT, 0755);
            FILE *lf = fopen(TM_ROOT "/language.txt", "w");
            if (lf) { fprintf(lf, "%s\n", choice); fclose(lf); }
        }
        char result[128];
        int n = snprintf(result, sizeof(result),
            "{\"lang\":\"%s\",\"choice\":\"%s\"}",
            effective_lang_tag(), valid ? choice : "auto");
        tm_reply(cs, 200, 0, result, (size_t)n,
                 "application/json; charset=utf-8");
        goto done;
    }
    if (!strcmp(target, "/cloudtest")) {
        // Autosync PS5: HTTPS reachability, plain text.
        char result[8192];
        size_t n = cloud_test(result, sizeof(result));
        tm_reply(cs, 200, 0, result, n, "text/plain; charset=utf-8");
        goto done;
    }
    if (!strcmp(target, "/cloudstatus") || !strcmp(target, "/cloudlogin/status")) {
        // v0.5: JSON with auto-backup line, accounts and login state.
        char result[6144];
        size_t n = cloud_status_json(result, sizeof(result));
        tm_reply(cs, 200, 0, result, n, "application/json; charset=utf-8");
        goto done;
    }
    if (!strcmp(target, "/cloudsync")) {
        // v0.6: upload pass now (also runs after the activation backup).
        cloud_sync_kick();
        char result[6144];
        size_t n = cloud_status_json(result, sizeof(result));
        tm_reply(cs, 200, 0, result, n, "application/json; charset=utf-8");
        goto done;
    }
    if (!strcmp(target, "/cloudconfig")) {
        // Advanced override only; empty fields keep embedded defaults.
        // Body is form-encoded; the secret is never echoed back.
        cloud_config_t over;
        cloud_config_overrides(&over);
        char v[256];
        tm_arg((char *)data, "google_client_id", v, sizeof(v));
        snprintf(over.google_id, sizeof(over.google_id), "%s", v);
        tm_arg((char *)data, "google_client_secret", v, sizeof(v));
        if (v[0]) snprintf(over.google_secret, sizeof(over.google_secret), "%s", v);
        cloud_config_save(&over);
        char result[6144];
        size_t n = cloud_status_json(result, sizeof(result));
        tm_reply(cs, 200, 0, result, n, "application/json; charset=utf-8");
        goto done;
    }
    if (!strcmp(target, "/cloudlogin/start")) {
        char provider[16]; tm_arg(q, "provider", provider, sizeof(provider));
        const char *err = (!provider[0] || !strcmp(provider, "google"))
                              ? cloud_login_start()
                              : "Provedor n\xc3\xa3o suportado.";
        if (err) cloud_login_set("error", err);
        char result[6144];
        size_t n = cloud_status_json(result, sizeof(result));
        tm_reply(cs, 200, 0, result, n, "application/json; charset=utf-8");
        goto done;
    }
    if (!strcmp(target, "/cloudlogout")) {
        cloud_logout();
        char result[6144];
        size_t n = cloud_status_json(result, sizeof(result));
        tm_reply(cs, 200, 0, result, n, "application/json; charset=utf-8");
        goto done;
    }
    if (!strcmp(target, "/op")) {
        char c[8]; tm_arg(q, "c", c, sizeof(c));
        int op = (int)strtol(c, NULL, 16); uint8_t rtype = 0;
        if (op != 0x36 && op != 0x37 && op != 0x80 && op != 0x81 && op != 0x82) goto done;
        if (op == 0x82 && strncmp((const char *)data, "probe:ps4list", 13) &&
            strncmp((const char *)data, "probe:ps4sysread:", 17)) {
            // v0.7: comandos de edição (unlock/lock/datas) removidos.
            const char *msg = "função removida: o Autosync PS5 só faz backup e restauração";
            tm_reply(cs, 200, 0, msg, strlen(msg), "text/plain; charset=utf-8");
            goto done;
        }
        // One at a time: these hook into a running process.
        static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
        int hooks = op == 0x82 || op == 0x37;
        if (hooks) pthread_mutex_lock(&lock);
        if (op == 0x82) tm_log((char *)data, 0, -1, "", 0);
        time_t t0 = time(NULL);
        uint32_t got = web_exec((uint8_t)op, (const char *)data, (uint32_t)len, &rtype, out, TM_MAX);
        if (op == 0x82) tm_log((char *)data, (long)(time(NULL) - t0), rtype, (char *)out, got);
        if (hooks) pthread_mutex_unlock(&lock);
        tm_reply(cs, 200, rtype, out, got, "application/octet-stream");
        goto done;
    }
    if (!strcmp(target, "/saves/status")) {
        // Poll leve: so linha/running/elapsed, sem enumerar nada e
        // sem esperar o worker (mount/upload longos nao travam).
        size_t o = sv_status_json(out, TM_MAX);
        tm_reply(cs, 200, 0, out, o, "application/json; charset=utf-8");
        goto done;
    }
    if (!strcmp(target, "/saves/list")) {
        // saves, sempre separados dos trofeus.
        size_t o = sv_list_json(out, TM_MAX);
        tm_reply(cs, 200, 0, out, o, "application/json; charset=utf-8");
        goto done;
    }
    if (!strcmp(target, "/saves/backup") || !strcmp(target, "/saves/restore") ||
        !strcmp(target, "/saves/delete")) {
        char title_id[16], zip_name[256], prune[8];
        tm_arg(q, "t", title_id, sizeof(title_id));
        tm_arg(q, "f", zip_name, sizeof(zip_name));
        tm_arg(q, "prune", prune, sizeof(prune));
        sv_job_t job;
        memset(&job, 0, sizeof(job));
        snprintf(job.uid, sizeof(job.uid), "%s", uid);
        snprintf(job.title_id, sizeof(job.title_id), "%s", title_id);
        job.ps4 = ps4;
        job.prune_previous = prune[0] == '1';
        job.delete_only = !strcmp(target, "/saves/delete");
        int valid = sv_uid_ok(uid);
        if (!strcmp(target, "/saves/backup"))
            valid = valid && sv_title_ok(title_id);
        else {
            // Nome novo ou antigo: o perfil vem do manifesto do zip.
            char bt[16] = "", bu[16] = "";
            valid = valid && sv_zip_name_ok(zip_name) &&
                    sv_backup_local_meta(zip_name, bt, sizeof(bt),
                                         bu, sizeof(bu),
                                         NULL, 0, NULL, 0) &&
                    !strcmp(bu, uid);
            snprintf(job.restore_zip, sizeof(job.restore_zip), "%s", zip_name);
        }
        if (!valid) {
            tm_text(cs, "pedido de save inválido");
            goto done;
        }
        if (!sv_job_start(&job))
            tm_text(cs, "já há uma operação de save em andamento");
        else
            tm_text(cs, NULL);
        goto done;
    }
    if (!strcmp(target, "/trophy/status")) {
        // Poll leve do status de trofeus (mesmo padrao dos saves):
        // linha de fase final/ao vivo acima do registro.
        char line[700], eline[1100], result[1400];
        trophy_line(line, sizeof(line));
        cloud_json_escape_into(eline, sizeof(eline), line);
        int n = snprintf(result, sizeof(result),
            "{\"line\":\"%s\",\"running\":%s,\"epoch\":%ld,"
            "\"tz_offset\":%ld}", eline,
            trophy_running() ? "true" : "false",
            (long)time(NULL), cloud_tz_offset());
        tm_reply(cs, 200, 0, result, (size_t)n,
                 "application/json; charset=utf-8");
        goto done;
    }
    if (!strcmp(target, "/records")) {
        size_t o = tm_records(out, TM_MAX);
        tm_reply(cs, 200, 0, out, o, "application/json");
        goto done;
    }
    if (!strcmp(target, "/stop")) {
        tm_text(cs, NULL);
        pthread_t t;
        if (!pthread_create(&t, NULL, tm_stop_thread, NULL)) pthread_detach(t);
        goto done;
    }
    if (!strcmp(target, "/allbackups")) {
        tm_reply(cs, 200, 0, out, tm_all_backups((char *)out, 60000), "text/plain");
        goto done;
    }
    // Everything below takes ids that end up in paths.
    if (!trophy_npwr_ok(npwr)) goto done;
    if (!strcmp(target, "/trp")) {
        char p[PATH_MAX];
        snprintf(p, sizeof(p), "/user/trophy/conf/%s/TROPHY.TRP", npwr);
        FILE *fp = fopen(p, "rb");
        size_t got = fp ? fread(out, 1, TM_MAX, fp) : 0;
        if (fp) fclose(fp);
        tm_reply(cs, got ? 200 : 404, 0, out, got, "application/octet-stream");
        goto done;
    }
    if (strlen(uid) != 8 || strspn(uid, "0123456789abcdefABCDEF") != 8) goto done;
    if (strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789-") != strlen(name)) goto done;

    if (!strcmp(target, "/save") && name[0]) {
        int r = tm_save(npwr, uid, ps4, name);
        if (r <= 0) {
            tm_text(cs, r < 0 ? "o backup falhou (reinicie o console se o banco de dados estiver ocupado)"
                      : "ainda não há dados de troféus, nada para salvar");
        } else {
            // v1.2.2-test: prune=1 apaga os anteriores datados
            // depois que o novo subir (original/auto mantidos).
            char prune[8], game[200];
            tm_arg(q, "prune", prune, sizeof(prune));
            tm_arg(q, "g", game, sizeof(game));
            int pruning = prune[0] == '1' &&
                          trophy_name_is_dated(name) &&
                          trophy_prune_start(npwr, uid, name, game);
            char result[128];
            int n = snprintf(result, sizeof(result),
                             "{\"ok\":true,\"prune\":%s}",
                             pruning ? "true" : "false");
            tm_reply(cs, 200, 0, result, (size_t)n,
                     "application/json; charset=utf-8");
        }
    } else if (!strcmp(target, "/delete") && name[0]) {
        // v1.2.2-test: apaga do Drive (PS5-Trophy-Backups) e do
        // console, como nos saves. drive: 1 nuvem, 0 nao estava,
        // -1 sem conta (so local).
        if (cloud_sync_running() || sv_running() || trophy_running()) {
            tm_text(cs, "aguarde a operação em andamento terminar "
                        "para apagar backups");
        } else {
            int drive_state = 0;
            char err[512] = "";
            if (!trophy_delete_backup(npwr, uid, name, &drive_state,
                                      err, sizeof(err))) {
                tm_text(cs, err[0] ? err
                                   : "não foi possível apagar o backup");
            } else {
                char result[128];
                int n = snprintf(result, sizeof(result),
                                 "{\"ok\":true,\"drive\":%d}",
                                 drive_state);
                tm_reply(cs, 200, 0, result, (size_t)n,
                         "application/json; charset=utf-8");
            }
        }
    } else if (!strcmp(target, "/restore") && name[0]) {
        tm_text(cs, tm_restore(npwr, uid, ps4, name));
    } else if (!strcmp(target, "/lock") || !strcmp(target, "/reset")) {
        // v0.7: edição de troféus removida — só backup e restauração.
        tm_text(cs, "função removida: o Autosync PS5 só faz backup e restauração");
    } else if (!strcmp(target, "/backups")) {
        char dir[PATH_MAX]; size_t o = 0;
        tm_bakdir(dir, sizeof(dir), npwr, uid, NULL);
        DIR *d = opendir(dir); struct dirent *e;
        while (d && (e = readdir(d)) && o < 60000)
            if (e->d_name[0] != '.') o += snprintf((char *)out + o, 300, "%s\n", e->d_name);
        if (d) closedir(d);
        tm_reply(cs, 200, 0, out, o, "text/plain");
    } else if ((!strcmp(target, "/file") || !strcmp(target, "/put")) && name[0]) {
        // only the set's own file names are accepted
        char f[4][128], flat[128], dir[PATH_MAX], p[PATH_MAX];
        int cnt = tm_files(npwr, ps4, f), ok = !strcmp(file, "tracker.db");
        for (int i = 0; i < cnt; i++) { tm_flat(flat, sizeof(flat), f[i]); ok |= !strcmp(file, flat); }
        ok |= !strcmp(target, "/put") && !strcmp(file, "clear");
        if (!ok) goto done;
        tm_bakdir(dir, sizeof(dir), npwr, uid, name);
        snprintf(p, sizeof(p), "%s/%s", dir, file);
        if (!strcmp(file, "clear")) {
            for (int i = 0; i < cnt; i++) { tm_flat(flat, sizeof(flat), f[i]);
                snprintf(p, sizeof(p), "%s/%s", dir, flat); unlink(p); }
            snprintf(p, sizeof(p), "%s/tracker.db", dir); unlink(p);
            tm_text(cs, NULL);
        } else if (!strcmp(target, "/put")) {
            if (!strcmp(name, "original")) goto done;
            tm_mkparent(dir);
            mkdir(dir, 0700);
            FILE *fp = fopen(p, "wb");
            int w = fp && fwrite(data, 1, len, fp) == len;
            if (fp && fclose(fp) != 0) w = 0;
            tm_text(cs, w ? NULL : "o envio falhou");
        } else {
            FILE *fp = fopen(p, "rb");
            size_t got = fp ? fread(out, 1, TM_MAX, fp) : 0;
            if (fp) fclose(fp);
            tm_reply(cs, fp ? 200 : 404, 0, out, got, "application/octet-stream");
        }
    }
done:
    free(data); free(out); close(cs);
}
