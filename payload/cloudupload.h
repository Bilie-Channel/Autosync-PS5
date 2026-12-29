// Autosync Trophies v1.0.1 — stage 4: upload console backups
// to Google Drive, folder "PS5-Trophy-Backups", in the
// same zip format and naming the PC app / Windows sync use, so both
// routes converge on the same cloud files instead of duplicating:
//   original/auto -> <NPWR>_<account>_<uid>_original.zip / _auto.zip
//   dated/manual  -> <NPWR>_<account>_<yyyyMMdd-HHmmss>_console.zip
// Zip entries: state files at their relative paths, manifest.json,
// tracker.db when present. Stored (uncompressed) ZIP written here:
// sizes are small and it avoids another library dependency.
// Dedupe via cloud/upload_state.txt (provider|zip|hash|cloud|mtime);
// cloud files are never deleted or overwritten — a same-name file
// with a different size gets a _console-suffixed sibling.
// Included from webpanel.h after cloudlogin.h; uses tm_files/tm_flat,
// cloud_http_ex, cloud_ensure_access. Tokens are never logged.

#ifndef TM_ROOT
#define TM_ROOT "/data/trophy_manager"
#endif
#define CLOUD_UPLOAD_STATE TM_ROOT "/cloud/upload_state.txt"
#define CLOUD_UPLOAD_LOG   TM_ROOT "/logs/cloudsync.log"
#define CLOUD_FOLDER_NAME  "PS5-Trophy-Backups"
#define CLOUD_ZIP_MAX      (96u << 20)

static pthread_mutex_t g_cloud_sync_mtx = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_cloud_sync_running = 0;
static volatile int g_cloud_sync_pending = 0;
static char g_cloud_sync_line[512] =
    "Nuvem: aguardando a primeira sincroniza\xc3\xa7\xc3\xa3o.";

static void cloud_sync_set_line(const char *s) {
    pthread_mutex_lock(&g_cloud_sync_mtx);
    snprintf(g_cloud_sync_line, sizeof(g_cloud_sync_line), "%s", s);
    pthread_mutex_unlock(&g_cloud_sync_mtx);
}

static void cloud_sync_line(char *out, size_t cap) {
    pthread_mutex_lock(&g_cloud_sync_mtx);
    snprintf(out, cap, "%s", g_cloud_sync_line);
    pthread_mutex_unlock(&g_cloud_sync_mtx);
}

static int cloud_sync_running(void) { return g_cloud_sync_running; }

static void cloud_sync_log(const char *fmt, ...) {
    mkdir(TM_ROOT, 0755);
    mkdir(TM_ROOT "/logs", 0755);
    FILE *f = fopen(CLOUD_UPLOAD_LOG, "a");
    if (!f) return;
    time_t now = time(NULL); char when[32]; struct tm tmv;
    gmtime_r(&now, &tmv); strftime(when, sizeof(when), "%F %T", &tmv);
    fprintf(f, "%s UTC ", when);
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f);
    fclose(f);
}

// ---------- stored ZIP writer ----------

static uint32_t cloud_crc32(const uint8_t *data, size_t len) {
    static uint32_t table[256];
    static int ready = 0;
    if (!ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++)
                c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        ready = 1;
    }
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++)
        crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

typedef struct { uint8_t *buf; size_t len, cap; int ok; } cloud_buf_t;

static void cloud_buf_put(cloud_buf_t *b, const void *data, size_t len) {
    if (!b->ok) return;
    if (b->len + len > CLOUD_ZIP_MAX) { b->ok = 0; return; }
    if (b->len + len > b->cap) {
        size_t cap = b->cap ? b->cap : 65536;
        while (cap < b->len + len) cap *= 2;
        uint8_t *p = realloc(b->buf, cap);
        if (!p) { b->ok = 0; return; }
        b->buf = p; b->cap = cap;
    }
    memcpy(b->buf + b->len, data, len);
    b->len += len;
}

static void cloud_buf_u16(cloud_buf_t *b, uint16_t v) {
    uint8_t x[2] = { (uint8_t)v, (uint8_t)(v >> 8) };
    cloud_buf_put(b, x, 2);
}

static void cloud_buf_u32(cloud_buf_t *b, uint32_t v) {
    uint8_t x[4] = { (uint8_t)v, (uint8_t)(v >> 8),
                     (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
    cloud_buf_put(b, x, 4);
}

typedef struct {
    char name[160];
    const uint8_t *data;
    size_t len;
    uint32_t crc;
    size_t offset;
} cloud_zip_entry_t;

// Builds a stored ZIP in memory. Fixed DOS date (2020-01-01) so the
// same backup always produces identical bytes and hash.
static int cloud_zip_build(cloud_zip_entry_t *entries, int count,
                           uint8_t **out, size_t *out_len) {
    cloud_buf_t b = { NULL, 0, 0, 1 };
    const uint16_t dos_time = 0;
    const uint16_t dos_date = (uint16_t)(((2020 - 1980) << 9) | (1 << 5) | 1);
    for (int i = 0; i < count; i++) {
        cloud_zip_entry_t *e = &entries[i];
        e->crc = cloud_crc32(e->data, e->len);
        e->offset = b.len;
        cloud_buf_u32(&b, 0x04034b50u);          // local file header
        cloud_buf_u16(&b, 20);                   // version needed
        cloud_buf_u16(&b, 0x0800);               // UTF-8 names
        cloud_buf_u16(&b, 0);                    // stored
        cloud_buf_u16(&b, dos_time);
        cloud_buf_u16(&b, dos_date);
        cloud_buf_u32(&b, e->crc);
        cloud_buf_u32(&b, (uint32_t)e->len);
        cloud_buf_u32(&b, (uint32_t)e->len);
        cloud_buf_u16(&b, (uint16_t)strlen(e->name));
        cloud_buf_u16(&b, 0);                    // extra
        cloud_buf_put(&b, e->name, strlen(e->name));
        cloud_buf_put(&b, e->data, e->len);
    }
    size_t central = b.len;
    for (int i = 0; i < count; i++) {
        cloud_zip_entry_t *e = &entries[i];
        cloud_buf_u32(&b, 0x02014b50u);          // central directory
        cloud_buf_u16(&b, 20);                   // version made by
        cloud_buf_u16(&b, 20);
        cloud_buf_u16(&b, 0x0800);
        cloud_buf_u16(&b, 0);
        cloud_buf_u16(&b, dos_time);
        cloud_buf_u16(&b, dos_date);
        cloud_buf_u32(&b, e->crc);
        cloud_buf_u32(&b, (uint32_t)e->len);
        cloud_buf_u32(&b, (uint32_t)e->len);
        cloud_buf_u16(&b, (uint16_t)strlen(e->name));
        cloud_buf_u16(&b, 0);                    // extra
        cloud_buf_u16(&b, 0);                    // comment
        cloud_buf_u16(&b, 0);                    // disk
        cloud_buf_u16(&b, 0);                    // internal attrs
        cloud_buf_u32(&b, 0);                    // external attrs
        cloud_buf_u32(&b, (uint32_t)e->offset);
        cloud_buf_put(&b, e->name, strlen(e->name));
    }
    size_t central_size = b.len - central;
    cloud_buf_u32(&b, 0x06054b50u);              // end of central dir
    cloud_buf_u16(&b, 0);
    cloud_buf_u16(&b, 0);
    cloud_buf_u16(&b, (uint16_t)count);
    cloud_buf_u16(&b, (uint16_t)count);
    cloud_buf_u32(&b, (uint32_t)central_size);
    cloud_buf_u32(&b, (uint32_t)central);
    cloud_buf_u16(&b, 0);
    if (!b.ok) { free(b.buf); return 0; }
    *out = b.buf;
    *out_len = b.len;
    return 1;
}

static uint64_t cloud_fnv64(const uint8_t *data, size_t len) {
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < len; i++) { h ^= data[i]; h *= 1099511628211ULL; }
    return h;
}

// ---------- backup enumeration ----------

typedef struct {
    char npwr[13], uid[9], account[17], name[32], dir[PATH_MAX];
    int ps4;
    long mtime;
} cloud_backup_t;

static int cloud_hex_ok(const char *s, size_t n) {
    if (strlen(s) != n) return 0;
    for (size_t i = 0; i < n; i++)
        if (!isxdigit((unsigned char)s[i])) return 0;
    return 1;
}

// Same naming the PC app and the Windows sync produce.
static void cloud_backup_zip_name(const cloud_backup_t *b,
                                  char *out, size_t cap) {
    const char *owner = b->account[0] ? b->account : b->uid;
    if (!strcmp(b->name, "original") || !strcmp(b->name, "auto"))
        snprintf(out, cap, "%s_%s_%s_%s.zip", b->npwr, owner, b->uid, b->name);
    else
        snprintf(out, cap, "%s_%s_%s_console.zip", b->npwr, owner, b->name);
}

static int cloud_backup_list(cloud_backup_t **out) {
    int count = 0, cap = 0;
    *out = NULL;
    DIR *d = opendir(TM_ROOT "/backups");
    struct dirent *g;
    while (d && (g = readdir(d))) {
        size_t l = strlen(g->d_name);
        if (l != 38 && l != 21) continue;
        if (strncmp(g->d_name, "NPWR", 4)) continue;
        char npwr[13], uid[9], account[17] = "";
        snprintf(npwr, sizeof(npwr), "%.12s", g->d_name);
        snprintf(uid, sizeof(uid), "%s", g->d_name + l - 8);
        if (l == 38) snprintf(account, sizeof(account), "%.16s", g->d_name + 13);
        if (!trophy_npwr_ok(npwr) || !cloud_hex_ok(uid, 8)) continue;
        if (account[0] && !cloud_hex_ok(account, 16)) account[0] = '\0';
        char gdir[PATH_MAX];
        snprintf(gdir, sizeof(gdir), TM_ROOT "/backups/%s", g->d_name);
        DIR *bd = opendir(gdir);
        struct dirent *e;
        while (bd && (e = readdir(bd))) {
            const char *name = e->d_name;
            if (name[0] == '.' || !strcmp(name, "import") ||
                !strcmp(name, "export")) continue;
            if (strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789-") != strlen(name))
                continue;
            char dir[PATH_MAX], p[PATH_MAX];
            snprintf(dir, sizeof(dir), "%s/%s", gdir, name);
            struct stat st;
            if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
            snprintf(p, sizeof(p), "%s/trophy_data_%s_trophy.img", dir, npwr);
            if (count == cap) {
                int c = cap ? cap * 2 : 64;
                cloud_backup_t *arr = realloc(*out, c * sizeof(*arr));
                if (!arr) { closedir(bd); closedir(d); return count; }
                *out = arr; cap = c;
            }
            cloud_backup_t *b = &(*out)[count++];
            memset(b, 0, sizeof(*b));
            snprintf(b->npwr, sizeof(b->npwr), "%s", npwr);
            snprintf(b->uid, sizeof(b->uid), "%s", uid);
            snprintf(b->account, sizeof(b->account), "%s", account);
            snprintf(b->name, sizeof(b->name), "%s", name);
            snprintf(b->dir, sizeof(b->dir), "%s", dir);
            b->ps4 = file_exists(p);
            b->mtime = (long)st.st_mtime;
        }
        if (bd) closedir(bd);
    }
    if (d) closedir(d);
    return count;
}

// Game name from the backup's tracker.db, like tm_all_backups.
static void cloud_backup_game(const cloud_backup_t *b, char *out, size_t cap) {
    snprintf(out, cap, "%s", b->npwr);
#ifndef CLOUD_UPLOAD_NO_SQLITE
    char p[PATH_MAX];
    snprintf(p, sizeof(p), "%s/tracker.db", b->dir);
    sqlite3 *h = NULL; sqlite3_stmt *st = NULL;
    if (file_exists(p) &&
        sqlite3_open_v2(p, &h, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK &&
        sqlite3_prepare_v2(h, "SELECT name FROM titles WHERE titleid=?",
                           -1, &st, NULL) == SQLITE_OK) {
        char key[48];
        snprintf(key, sizeof(key), "%s:%s", b->ps4 ? "10" : "20", b->npwr);
        sqlite3_bind_text(st, 1, key, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(st) == SQLITE_ROW && sqlite3_column_text(st, 0))
            snprintf(out, cap, "%s", (const char *)sqlite3_column_text(st, 0));
    }
    sqlite3_finalize(st);
    if (h) sqlite3_close(h);
#endif
}

static uint8_t *cloud_read_whole(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || (size_t)n > CLOUD_ZIP_MAX) { fclose(f); return NULL; }
    uint8_t *buf = malloc(n ? n : 1);
    if (!buf) { fclose(f); return NULL; }
    if (n && fread(buf, 1, n, f) != (size_t)n) { free(buf); fclose(f); return NULL; }
    fclose(f);
    *len = (size_t)n;
    return buf;
}

// Builds the PC-format zip for one backup folder. Caller frees.
static int cloud_backup_zip(const cloud_backup_t *b,
                            uint8_t **out, size_t *out_len, uint64_t *hash) {
    char f[4][128], flat[128], path[PATH_MAX];
    int n = tm_files(b->npwr, b->ps4, f);
    cloud_zip_entry_t entries[8];
    uint8_t *datas[8] = { NULL };
    int count = 0, present = 0;
    char files_json[1024] = "", missing_json[1024] = "";
    for (int i = 0; i < n; i++) {
        tm_flat(flat, sizeof(flat), f[i]);
        snprintf(path, sizeof(path), "%s/%s", b->dir, flat);
        size_t len = 0;
        uint8_t *data = cloud_read_whole(path, &len);
        char esc[300];
        cloud_json_escape_into(esc, sizeof(esc), f[i]);
        char *dst = data ? files_json : missing_json;
        size_t used = strlen(dst);
        snprintf(dst + used, 1024 - used, "%s\"%s\"", used ? "," : "", esc);
        if (!data) continue;
        present++;
        datas[count] = data;
        snprintf(entries[count].name, sizeof(entries[count].name), "%s", f[i]);
        entries[count].data = data;
        entries[count].len = len;
        count++;
    }
    if (!present) {
        for (int i = 0; i < count; i++) free(datas[i]);
        return 0;
    }
    snprintf(path, sizeof(path), "%s/tracker.db", b->dir);
    size_t tracker_len = 0;
    uint8_t *tracker = cloud_read_whole(path, &tracker_len);

    char game[256], egame[600], manifest[2400];
    cloud_backup_game(b, game, sizeof(game));
    cloud_json_escape_into(egame, sizeof(egame), game);
    snprintf(manifest, sizeof(manifest),
             "{\"Game\":\"%s\",\"Npwr\":\"%s\",\"User\":\"%s\",\"Ps4\":%s,"
             "\"Files\":[%s],\"Missing\":[%s],\"Tracker\":%s,"
             "\"Unlocked\":null,\"Account\":%s%s%s}",
             egame, b->npwr, b->uid, b->ps4 ? "true" : "false",
             files_json, missing_json, tracker ? "true" : "false",
             b->account[0] ? "\"" : "", b->account[0] ? b->account : "null",
             b->account[0] ? "\"" : "");
    datas[count] = (uint8_t *)strdup(manifest);
    snprintf(entries[count].name, sizeof(entries[count].name), "manifest.json");
    entries[count].data = datas[count];
    entries[count].len = strlen(manifest);
    count++;
    if (tracker) {
        datas[count] = tracker;
        snprintf(entries[count].name, sizeof(entries[count].name), "tracker.db");
        entries[count].data = tracker;
        entries[count].len = tracker_len;
        count++;
    }
    int ok = datas[count - 1] != NULL &&
             cloud_zip_build(entries, count, out, out_len);
    for (int i = 0; i < count; i++) free(datas[i]);
    if (ok && hash) *hash = cloud_fnv64(*out, *out_len);
    return ok;
}

// ---------- upload state (dedupe manifest) ----------

typedef struct {
    char provider[12], zip[160], cloud[200];
    uint64_t hash;
    long mtime;
} cloud_upload_entry_t;
static cloud_upload_entry_t *g_upload_entries = NULL;
static int g_upload_count = 0, g_upload_cap = 0;

static cloud_upload_entry_t *cloud_upload_find(const char *provider,
                                               const char *zip) {
    for (int i = 0; i < g_upload_count; i++)
        if (!strcmp(g_upload_entries[i].provider, provider) &&
            !strcmp(g_upload_entries[i].zip, zip))
            return &g_upload_entries[i];
    return NULL;
}

static void cloud_upload_record(const char *provider, const char *zip,
                                uint64_t hash, const char *cloud, long mtime) {
    cloud_upload_entry_t *e = cloud_upload_find(provider, zip);
    if (!e) {
        if (g_upload_count == g_upload_cap) {
            int c = g_upload_cap ? g_upload_cap * 2 : 64;
            cloud_upload_entry_t *p = realloc(g_upload_entries, c * sizeof(*p));
            if (!p) return;
            g_upload_entries = p; g_upload_cap = c;
        }
        e = &g_upload_entries[g_upload_count++];
        snprintf(e->provider, sizeof(e->provider), "%s", provider);
        snprintf(e->zip, sizeof(e->zip), "%s", zip);
    }
    e->hash = hash;
    e->mtime = mtime;
    snprintf(e->cloud, sizeof(e->cloud), "%s", cloud);
}

static void cloud_upload_load_state(void) {
    g_upload_count = 0;
    FILE *f = fopen(CLOUD_UPLOAD_STATE, "r");
    if (!f) return;
    char line[640], provider[12], zip[160], cloud[200];
    unsigned long long hash; long mtime;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%11[^|]|%159[^|]|%llx|%199[^|]|%ld",
                   provider, zip, &hash, cloud, &mtime) == 5)
            cloud_upload_record(provider, zip, (uint64_t)hash, cloud, mtime);
    }
    fclose(f);
}

static void cloud_upload_save_state(void) {
    cloud_ensure_dir();
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof(tmp), CLOUD_UPLOAD_STATE ".tmp");
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    for (int i = 0; i < g_upload_count; i++) {
        cloud_upload_entry_t *e = &g_upload_entries[i];
        fprintf(f, "%s|%s|%llx|%s|%ld\n", e->provider, e->zip,
                (unsigned long long)e->hash, e->cloud, e->mtime);
    }
    if (fclose(f) == 0) rename(tmp, CLOUD_UPLOAD_STATE);
    else unlink(tmp);
}

// ---------- cloud folder listing ----------

typedef struct { char name[200]; long long size; } cloud_remote_t;
static cloud_remote_t *g_remote[1] = { NULL };
static int g_remote_count[1] = { 0 }, g_remote_cap[1] = { 0 };

static void cloud_remote_reset(void) {
    g_remote_count[0] = 0;
}

static void cloud_remote_add(const char *name, long long size) {
    int s = 0;
    for (int i = 0; i < g_remote_count[s]; i++)
        if (!strcmp(g_remote[s][i].name, name)) {
            if (size >= 0) g_remote[s][i].size = size;
            return;
        }
    if (g_remote_count[s] == g_remote_cap[s]) {
        int c = g_remote_cap[s] ? g_remote_cap[s] * 2 : 128;
        cloud_remote_t *p = realloc(g_remote[s], c * sizeof(*p));
        if (!p) return;
        g_remote[s] = p; g_remote_cap[s] = c;
    }
    snprintf(g_remote[s][g_remote_count[s]].name,
             sizeof(g_remote[s][g_remote_count[s]].name), "%s", name);
    g_remote[s][g_remote_count[s]].size = size;
    g_remote_count[s]++;
}

static cloud_remote_t *cloud_remote_find(const char *name) {
    int s = 0;
    for (int i = 0; i < g_remote_count[s]; i++)
        if (!strcmp(g_remote[s][i].name, name)) return &g_remote[s][i];
    return NULL;
}

// Extracts {name,size} pairs from a Drive files list.
// Drive reports size as a string.
static void cloud_remote_parse(const char *json) {
    const char *p = json;
    while ((p = strchr(p, '{')) != NULL) {
        const char *close = strchr(p, '}');
        if (!close) return;
        size_t len = (size_t)(close - p + 1);
        if (len < 2048) {
            char obj[2048], name[200], size_s[32];
            memcpy(obj, p, len);
            obj[len] = '\0';
            if (cloud_json_string(obj, "name", name, sizeof(name)) && name[0]) {
                long long size = -1;
                long v;
                if (cloud_json_string(obj, "size", size_s, sizeof(size_s)))
                    size = strtoll(size_s, NULL, 10);
                else if (cloud_json_number(obj, "size", &v))
                    size = v;
                cloud_remote_add(name, size);
            }
        }
        p = close + 1;
    }
}

// Picks the cloud name for one zip: the plain name when free, the
// plain name again when an identical-size file is already there
// (already_there=1), otherwise a _console-suffixed sibling. Never
// overwrites.
static void cloud_pick_name(const char *zip_name, size_t zip_len,
                            char *out, size_t cap, int *already_there) {
    *already_there = 0;
    char base[180];
    snprintf(base, sizeof(base), "%s", zip_name);
    size_t bl = strlen(base);
    if (bl > 4 && !strcmp(base + bl - 4, ".zip")) base[bl - 4] = '\0';
    for (int attempt = 0; attempt < 20; attempt++) {
        if (attempt == 0)
            snprintf(out, cap, "%s", zip_name);
        else if (attempt == 1)
            snprintf(out, cap, "%s_console.zip", base);
        else
            snprintf(out, cap, "%s_console%d.zip", base, attempt);
        cloud_remote_t *r = cloud_remote_find(out);
        if (!r) return;
        if (r->size == (long long)zip_len) { *already_there = 1; return; }
    }
    snprintf(out, cap, "%s_console_%ld.zip", base, (long)time(NULL));
}

// ---------- providers ----------

typedef struct {
    const char *id;              // "google"
    const char *label;           // "Google Drive"
    cloud_tokens_t tok;
    char folder_id[256];         // Drive only
    int ready, uploaded, skipped, failed;
    char error[256];
} cloud_provider_t;

// Records "action (HTTP nnn, reason)" in pr->error. The caller paths
// surface pr->error both in the panel status line and cloudsync.log,
// so a bare 403 becomes e.g. "não conseguiu criar a pasta (HTTP 403,
// accessNotConfigured)" instead of hiding Google's reason.
static void cloud_provider_http_error(cloud_provider_t *pr,
                                      const char *action, long http,
                                      const char *resp) {
    char detail[112];
    cloud_error_detail(resp, detail, sizeof(detail));
    snprintf(pr->error, sizeof(pr->error), "%s (HTTP %ld%s%s)",
             action, http, detail[0] ? ", " : "", detail);
}

static int cloud_api(cloud_provider_t *pr, const char *url,
                     const char *method, const void *body, size_t body_len,
                     const char *content_type,
                     char *resp, size_t resp_cap, long *http,
                     char *location, size_t location_cap) {
    CURLcode res = cloud_http_ex(url, method, body, body_len, content_type,
                                 pr->tok.access, resp, resp_cap, http,
                                 location, location_cap,
                                 body_len > (1u << 20) ? 300 : 60);
    if (res != CURLE_OK) {
        snprintf(pr->error, sizeof(pr->error), "sem conex\xc3\xa3o (curl %d)",
                 (int)res);
        return 0;
    }
    return 1;
}

static int cloud_drive_prepare(cloud_provider_t *pr) {
    static char resp[262144];
    char q[512], eq[1600], url[2200];
    long http = 0;
    snprintf(q, sizeof(q),
             "name='%s' and mimeType='application/vnd.google-apps.folder' "
             "and trashed=false", CLOUD_FOLDER_NAME);
    cloud_form_escape(q, eq, sizeof(eq));
    snprintf(url, sizeof(url),
             "https://www.googleapis.com/drive/v3/files?q=%s"
             "&fields=files(id,name)&spaces=drive&pageSize=10", eq);
    if (!cloud_api(pr, url, NULL, NULL, 0, NULL,
                   resp, sizeof(resp), &http, NULL, 0))
        return 0;
    if (http == 401) return -1;
    if (http != 200 || !cloud_json_string(resp, "id", pr->folder_id,
                                          sizeof(pr->folder_id))) {
        // Folder not found among app-visible files: create it.
        char body[256];
        snprintf(body, sizeof(body),
                 "{\"name\":\"%s\",\"mimeType\":"
                 "\"application/vnd.google-apps.folder\"}", CLOUD_FOLDER_NAME);
        if (!cloud_api(pr, "https://www.googleapis.com/drive/v3/files",
                       "POST", body, strlen(body), "application/json",
                       resp, sizeof(resp), &http, NULL, 0))
            return 0;
        if (http == 401) return -1;
        if ((http != 200 && http != 201) ||
            !cloud_json_string(resp, "id", pr->folder_id,
                               sizeof(pr->folder_id))) {
            cloud_provider_http_error(pr,
                "n\xc3\xa3o conseguiu criar a pasta", http, resp);
            return 0;
        }
    }
    cloud_remote_reset();
    char page_token[512] = "";
    for (int page = 0; page < 10; page++) {
        snprintf(q, sizeof(q), "'%s' in parents and trashed=false",
                 pr->folder_id);
        cloud_form_escape(q, eq, sizeof(eq));
        char et[1600] = "";
        if (page_token[0]) {
            char tmp[1600];
            cloud_form_escape(page_token, tmp, sizeof(tmp));
            snprintf(et, sizeof(et), "&pageToken=%s", tmp);
        }
        snprintf(url, sizeof(url),
                 "https://www.googleapis.com/drive/v3/files?q=%s"
                 "&fields=nextPageToken,files(name,size)&pageSize=1000%s",
                 eq, et);
        if (!cloud_api(pr, url, NULL, NULL, 0, NULL,
                       resp, sizeof(resp), &http, NULL, 0))
            return 0;
        if (http == 401) return -1;
        if (http != 200) {
            cloud_provider_http_error(pr,
                "n\xc3\xa3o conseguiu listar a pasta", http, resp);
            return 0;
        }
        cloud_remote_parse(resp);
        if (!cloud_json_string(resp, "nextPageToken",
                               page_token, sizeof(page_token)) ||
            !page_token[0])
            break;
    }
    return 1;
}

static int cloud_drive_upload(cloud_provider_t *pr, const char *cloud_name,
                              const uint8_t *zip, size_t zip_len) {
    static char resp[65536];
    char ename[600], body[1200], location[1024] = "";
    long http = 0;
    cloud_json_escape_into(ename, sizeof(ename), cloud_name);
    snprintf(body, sizeof(body),
             "{\"name\":\"%s\",\"parents\":[\"%s\"],"
             "\"mimeType\":\"application/zip\"}", ename, pr->folder_id);
    if (!cloud_api(pr,
                   "https://www.googleapis.com/upload/drive/v3/files"
                   "?uploadType=resumable",
                   "POST", body, strlen(body), "application/json",
                   resp, sizeof(resp), &http, location, sizeof(location)))
        return 0;
    if (http == 401) return -1;
    if ((http != 200 && http != 201) || !location[0]) {
        cloud_provider_http_error(pr, "o Drive recusou o envio",
                                  http, resp);
        return 0;
    }
    if (!cloud_api(pr, location, "PUT", zip, zip_len, "application/zip",
                   resp, sizeof(resp), &http, NULL, 0))
        return 0;
    if (http == 401) return -1;
    if (http != 200 && http != 201) {
        cloud_provider_http_error(pr, "o Drive recusou o arquivo",
                                  http, resp);
        return 0;
    }
    return 1;
}

static int cloud_provider_prepare(cloud_provider_t *pr) {
    if (!cloud_ensure_access(&pr->tok)) {
        if (pr->tok.refresh[0] || pr->tok.access[0])
            snprintf(pr->error, sizeof(pr->error),
                     "login expirou; conecte de novo no painel");
        return 0;
    }
    int r = cloud_drive_prepare(pr);
    if (r == -1) {   // 401: force one refresh and retry
        pr->tok.expires_at = 0;
        cloud_tokens_save(&pr->tok);
        if (!cloud_ensure_access(&pr->tok)) {
            snprintf(pr->error, sizeof(pr->error),
                     "login expirou; conecte de novo no painel");
            return 0;
        }
        r = cloud_drive_prepare(pr);
        if (r == -1) {
            snprintf(pr->error, sizeof(pr->error),
                     "login recusado; conecte de novo no painel");
            return 0;
        }
    }
    pr->ready = r == 1;
    return pr->ready;
}

// ---------- sync run ----------

static void cloud_sync_run(void) {
    // Serialize with the auto-backup pass: never zip a folder tm_save
    // is replacing.
    for (int i = 0; i < 1200 && cloud_auto_running(); i++) usleep(500000);
    cloud_sync_set_line("Nuvem: sincronizando...");
    cloud_upload_load_state();
    cloud_backup_t *backups = NULL;
    int total = cloud_backup_list(&backups);

    cloud_provider_t providers[1] = {
        { "google", "Google Drive", { { 0 } }, "", 0, 0, 0, 0, "" },
    };
    int any_connected = 0;
    for (int i = 0; i < 1; i++) {
        cloud_tokens_t probe;
        if (cloud_tokens_load(&probe)) {
            any_connected = 1;
            cloud_provider_prepare(&providers[i]);
            if (!providers[i].ready)
                cloud_sync_log("%s: %s", providers[i].id,
                               providers[i].error[0] ? providers[i].error
                                                     : "nao pronto");
        }
    }
    if (!any_connected) {
        cloud_sync_set_line("Nuvem: nenhuma conta conectada. Toque em "
                            "Conectar Google.");
        free(backups);
        return;
    }

    for (int i = 0; i < total; i++) {
        cloud_backup_t *b = &backups[i];
        char zip_name[160];
        cloud_backup_zip_name(b, zip_name, sizeof(zip_name));
        int needed = 0;
        for (int p = 0; p < 1; p++) {
            if (!providers[p].ready) continue;
            cloud_upload_entry_t *e =
                cloud_upload_find(providers[p].id, zip_name);
            if (!e || e->mtime != b->mtime) needed = 1;
            else providers[p].skipped++;
        }
        if (!needed) continue;
        uint8_t *zip = NULL;
        size_t zip_len = 0;
        uint64_t hash = 0;
        if (!cloud_backup_zip(b, &zip, &zip_len, &hash)) {
            cloud_sync_log("skip %s: sem arquivos ou zip falhou", zip_name);
            continue;
        }
        for (int p = 0; p < 1; p++) {
            cloud_provider_t *pr = &providers[p];
            if (!pr->ready) continue;
            cloud_upload_entry_t *e = cloud_upload_find(pr->id, zip_name);
            if (e && e->hash == hash) {
                e->mtime = b->mtime;   // same content, refresh the stamp
                pr->skipped++;
                continue;
            }
            char cloud_name[200];
            int already = 0;
            cloud_pick_name(zip_name, zip_len, cloud_name,
                            sizeof(cloud_name), &already);
            if (already) {
                cloud_upload_record(pr->id, zip_name, hash, cloud_name,
                                    b->mtime);
                pr->skipped++;
                continue;
            }
            int r = cloud_drive_upload(pr, cloud_name, zip, zip_len);
            if (r == 1) {
                cloud_upload_record(pr->id, zip_name, hash, cloud_name,
                                    b->mtime);
                cloud_remote_add(cloud_name, (long long)zip_len);
                pr->uploaded++;
                cloud_sync_log("%s: enviado %s (%zu bytes)",
                               pr->id, cloud_name, zip_len);
            } else {
                pr->failed++;
                cloud_sync_log("%s: falhou %s: %s", pr->id, cloud_name,
                               pr->error[0] ? pr->error : "erro");
                if (r == -1) pr->ready = 0;   // login died mid-run
            }
        }
        free(zip);
    }
    cloud_upload_save_state();
    free(backups);

    char when[16], line[512], parts[400] = "";
    time_t now = time(NULL); struct tm tmv;
    localtime_r(&now, &tmv); strftime(when, sizeof(when), "%H:%M", &tmv);
    for (int p = 0; p < 1; p++) {
        cloud_provider_t *pr = &providers[p];
        cloud_tokens_t probe;
        if (!cloud_tokens_load(&probe)) continue;
        char part[320], sent[128], fail[192];
        if (pr->uploaded == 0)
            snprintf(sent, sizeof(sent), "nada novo para enviar ao %s", pr->label);
        else if (pr->uploaded == 1)
            snprintf(sent, sizeof(sent), "1 backup enviado ao %s", pr->label);
        else
            snprintf(sent, sizeof(sent), "%d backups enviados ao %s",
                     pr->uploaded, pr->label);
        if (pr->failed == 1)
            snprintf(fail, sizeof(fail), "1 falhou (%s)",
                     pr->error[0] ? pr->error : "erro");
        else if (pr->failed > 1)
            snprintf(fail, sizeof(fail), "%d falharam (%s)", pr->failed,
                     pr->error[0] ? pr->error : "erro");
        else if (!pr->ready && pr->error[0])
            snprintf(fail, sizeof(fail), "erro no %s (%s)",
                     pr->label, pr->error);
        else
            fail[0] = 0;
        if (fail[0] && pr->uploaded > 0)
            snprintf(part, sizeof(part), "%s; %s", sent, fail);
        else if (fail[0])
            snprintf(part, sizeof(part), "%s", fail);
        else
            snprintf(part, sizeof(part), "%s", sent);
        size_t used = strlen(parts);
        snprintf(parts + used, sizeof(parts) - used, "%s%s",
                 used ? ", " : "", part);
    }
    if (parts[0])
        snprintf(line, sizeof(line), "Nuvem: %s \xc2\xb7 %s.", parts, when);
    else
        snprintf(line, sizeof(line),
                 "Nuvem: Google Drive n\xc3\xa3o conectado \xc2\xb7 %s.", when);
    cloud_sync_set_line(line);
    cloud_sync_log("done: google up=%d skip=%d fail=%d",
                   providers[0].uploaded, providers[0].skipped,
                   providers[0].failed);
}

static void *cloud_sync_thread(void *arg) {
    (void)arg;
    __sync_fetch_and_add(&g_busy, 1);
    do {
        g_cloud_sync_pending = 0;
        cloud_sync_run();
    } while (g_cloud_sync_pending);
    g_cloud_sync_running = 0;
    __sync_fetch_and_sub(&g_busy, 1);
    return NULL;
}

// Starts an upload pass in the background (after the auto-backup pass
// on activation, or from the panel button). A second kick while one
// is running queues exactly one more pass.
static void cloud_sync_kick(void) {
    if (g_cloud_sync_running) { g_cloud_sync_pending = 1; return; }
    g_cloud_sync_running = 1;
    pthread_t t; pthread_attr_t a;
    pthread_attr_init(&a); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&a, 4 * 1024 * 1024);
    if (pthread_create(&t, &a, cloud_sync_thread, NULL) != 0) {
        g_cloud_sync_running = 0;
        cloud_sync_set_line("Nuvem: n\xc3\xa3o conseguiu iniciar a "
                            "sincroniza\xc3\xa7\xc3\xa3o.");
    }
    pthread_attr_destroy(&a);
}
