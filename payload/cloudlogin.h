// Autosync PS5 v1.2.2-test — QR/device-code login for
// Google Drive. DISTRIBUTION MODEL: the OAuth apps are
// registered once by the publisher (Fernando) and the client IDs are
// embedded below as defaults, so community users only tap Conectar,
// scan the QR with their phone and approve their own account once;
// tokens stay on their own console. The panel config fields are an
// optional advanced override. Included from webpanel.h after
// autobackup.h; uses cloud_http/cloud_json_* from cloud.h.
// Secrets and tokens are never logged.

#ifndef TM_ROOT
#define TM_ROOT "/data/trophy_manager"
#endif
#define CLOUD_DIR          TM_ROOT "/cloud"
#define CLOUD_CONFIG_FILE  CLOUD_DIR "/config.json"
#define CLOUD_GOOGLE_TOKENS    CLOUD_DIR "/google_tokens.json"

// ---- Publisher OAuth apps (fill before the distribution build) ----
// Google: "TVs and Limited Input devices" client in Google Cloud
// Console with the Drive API enabled. The secret of an installed-app
// client is not confidential; embedding it is accepted practice.
#define GOOGLE_CLIENT_ID_DEFAULT     "COLE_O_ID_DO_SEU_CLIENTE_GOOGLE"
#define GOOGLE_CLIENT_SECRET_DEFAULT "COLE_O_SEGREDO_DO_SEU_CLIENTE_GOOGLE"

static int cloud_is_placeholder(const char *s) {
    return !s || !s[0] || !strncmp(s, "PREENCHER_", 10);
}

typedef struct {
    char google_id[256];
    char google_secret[256];
} cloud_config_t;

typedef struct {
    char access[4096];
    char refresh[4096];
    long expires_at;          // unix time; 0 = unknown/expired
    char account[256];        // email/name shown in the panel
} cloud_tokens_t;

static void cloud_ensure_dir(void) {
    mkdir(TM_ROOT, 0755);
    mkdir(CLOUD_DIR, 0700);
}

static char *cloud_read_file(const char *path, size_t cap) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char *buf = malloc(cap);
    if (!buf) { fclose(f); return NULL; }
    size_t n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = '\0';
    return buf;
}

// JSON string escaping for the files we write ourselves.
static size_t cloud_json_escape_into(char *out, size_t cap, const char *s) {
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p && o + 8 < cap; p++) {
        if (*p == '"' || *p == '\\') { out[o++] = '\\'; out[o++] = *p; }
        else if (*p < 0x20) o += snprintf(out + o, cap - o, "\\u%04x", *p);
        else out[o++] = *p;
    }
    if (o < cap) out[o] = '\0';
    return o;
}

static int cloud_write_file(const char *path, const char *text) {
    cloud_ensure_dir();
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return 0;
    size_t len = strlen(text);
    int ok = fwrite(text, 1, len, f) == len;
    if (fclose(f) != 0) ok = 0;
    if (ok && rename(tmp, path) != 0) ok = 0;
    if (!ok) unlink(tmp);
    return ok;
}

// Effective config: panel override file wins field by field over the
// embedded publisher defaults.
static void cloud_config_load(cloud_config_t *cfg) {
    snprintf(cfg->google_id, sizeof(cfg->google_id), "%s", GOOGLE_CLIENT_ID_DEFAULT);
    snprintf(cfg->google_secret, sizeof(cfg->google_secret), "%s", GOOGLE_CLIENT_SECRET_DEFAULT);
    char *json = cloud_read_file(CLOUD_CONFIG_FILE, 8192);
    if (!json) return;
    char v[256];
    if (cloud_json_string(json, "google_client_id", v, sizeof(v)) && v[0])
        snprintf(cfg->google_id, sizeof(cfg->google_id), "%s", v);
    if (cloud_json_string(json, "google_client_secret", v, sizeof(v)) && v[0])
        snprintf(cfg->google_secret, sizeof(cfg->google_secret), "%s", v);
    free(json);
}

// Saves only the override fields (empty = use embedded default).
static int cloud_config_save(const cloud_config_t *over) {
    char gi[600], gs[600], text[1600];
    cloud_json_escape_into(gi, sizeof(gi), over->google_id);
    cloud_json_escape_into(gs, sizeof(gs), over->google_secret);
    snprintf(text, sizeof(text),
             "{\"google_client_id\":\"%s\",\"google_client_secret\":\"%s\"}\n",
             gi, gs);
    return cloud_write_file(CLOUD_CONFIG_FILE, text);
}

// Current override values only (for the panel form; defaults not shown).
static void cloud_config_overrides(cloud_config_t *over) {
    memset(over, 0, sizeof(*over));
    char *json = cloud_read_file(CLOUD_CONFIG_FILE, 8192);
    if (!json) return;
    cloud_json_string(json, "google_client_id", over->google_id, sizeof(over->google_id));
    cloud_json_string(json, "google_client_secret", over->google_secret, sizeof(over->google_secret));
    free(json);
}

static int cloud_tokens_load(cloud_tokens_t *tok) {
    memset(tok, 0, sizeof(*tok));
    char *json = cloud_read_file(CLOUD_GOOGLE_TOKENS, 16384);
    if (!json) return 0;
    cloud_json_string(json, "access_token", tok->access, sizeof(tok->access));
    cloud_json_string(json, "refresh_token", tok->refresh, sizeof(tok->refresh));
    cloud_json_string(json, "account", tok->account, sizeof(tok->account));
    long exp = 0;
    if (cloud_json_number(json, "expires_at", &exp)) tok->expires_at = exp;
    free(json);
    return tok->access[0] || tok->refresh[0];
}

static int cloud_tokens_save(const cloud_tokens_t *tok) {
    static char text[20000];
    static char ea[9000], er[9000], ec[600];
    cloud_json_escape_into(ea, sizeof(ea), tok->access);
    cloud_json_escape_into(er, sizeof(er), tok->refresh);
    cloud_json_escape_into(ec, sizeof(ec), tok->account);
    snprintf(text, sizeof(text),
             "{\"access_token\":\"%s\",\"refresh_token\":\"%s\","
             "\"expires_at\":%ld,\"account\":\"%s\"}\n",
             ea, er, tok->expires_at, ec);
    return cloud_write_file(CLOUD_GOOGLE_TOKENS, text);
}

// ---- login state machine (one login at a time) ----
// state: idle | starting | waiting | done | error
static pthread_mutex_t g_cloud_login_mtx = PTHREAD_MUTEX_INITIALIZER;
static char g_login_state[16] = "idle";
static char g_login_provider[16] = "";
static char g_login_user_code[64] = "";
static char g_login_url[256] = "";
static char g_login_message[512] = "";

static void cloud_login_set(const char *state, const char *message) {
    pthread_mutex_lock(&g_cloud_login_mtx);
    snprintf(g_login_state, sizeof(g_login_state), "%s", state);
    if (message) snprintf(g_login_message, sizeof(g_login_message), "%s", message);
    pthread_mutex_unlock(&g_cloud_login_mtx);
}

// Parses an OAuth token reply into tok. Keeps the previous refresh
// token/account when the reply omits them (Google refresh replies do).
// Returns 1 when an access token arrived.
static int cloud_tokens_from_reply(const char *json, cloud_tokens_t *tok) {
    char access[4096];
    if (!cloud_json_string(json, "access_token", access, sizeof(access)) || !access[0])
        return 0;
    snprintf(tok->access, sizeof(tok->access), "%s", access);
    char refresh[4096];
    if (cloud_json_string(json, "refresh_token", refresh, sizeof(refresh)) && refresh[0])
        snprintf(tok->refresh, sizeof(tok->refresh), "%s", refresh);
    long expires_in = 3600;
    cloud_json_number(json, "expires_in", &expires_in);
    if (expires_in <= 0) expires_in = 3600;
    tok->expires_at = (long)time(NULL) + expires_in;
    return 1;
}

// Best-effort account label after login; failure keeps "conectado".
static void cloud_fetch_account(cloud_tokens_t *tok) {
    static char resp[8192];
    long http = 0;
    if (cloud_http("https://www.googleapis.com/oauth2/v3/userinfo", NULL,
                   tok->access, resp, sizeof(resp), &http) != CURLE_OK ||
        http != 200)
        return;
    char v[256];
    if (cloud_json_string(resp, "email", v, sizeof(v)) && v[0])
        snprintf(tok->account, sizeof(tok->account), "%s", v);
    else if (cloud_json_string(resp, "name", v, sizeof(v)) && v[0])
        snprintf(tok->account, sizeof(tok->account), "%s", v);
}

// Refreshes the access token when expired (or expiring within 60s).
// Returns 1 with a usable access token in tok. The upload stage
// (next) is its first caller; host-tested in v0.5.
__attribute__((unused))
static int cloud_ensure_access(cloud_tokens_t *tok) {
    if (!cloud_tokens_load(tok)) return 0;
    if (tok->access[0] && tok->expires_at > (long)time(NULL) + 60) return 1;
    if (!tok->refresh[0]) return tok->access[0] != 0;
    cloud_config_t cfg;
    cloud_config_load(&cfg);
    char body[8192] = "";
    cloud_form_add(body, sizeof(body), "client_id", cfg.google_id);
    cloud_form_add(body, sizeof(body), "client_secret", cfg.google_secret);
    cloud_form_add(body, sizeof(body), "grant_type", "refresh_token");
    cloud_form_add(body, sizeof(body), "refresh_token", tok->refresh);
    static char resp[16384];
    long http = 0;
    if (cloud_http("https://oauth2.googleapis.com/token", body, NULL, resp,
                   sizeof(resp), &http) != CURLE_OK ||
        http != 200 || !cloud_tokens_from_reply(resp, tok))
        return 0;
    cloud_tokens_save(tok);
    return 1;
}

// One poll of the token endpoint. Returns: 1 done, 0 keep waiting,
// -1 fatal (message set in PT). *interval grows on slow_down.
static int cloud_login_poll_once(const cloud_config_t *cfg,
                                 const char *device_code, long *interval) {
    char body[8192] = "";
    const char *url = "https://oauth2.googleapis.com/token";
    cloud_form_add(body, sizeof(body), "client_id", cfg->google_id);
    cloud_form_add(body, sizeof(body), "client_secret", cfg->google_secret);
    cloud_form_add(body, sizeof(body), "grant_type",
                   "urn:ietf:params:oauth:grant-type:device_code");
    cloud_form_add(body, sizeof(body), "device_code", device_code);
    static char resp[16384];
    long http = 0;
    CURLcode res = cloud_http(url, body, NULL, resp, sizeof(resp), &http);
    if (res != CURLE_OK) {
        // Transient network failure while the user approves: keep
        // waiting until the code itself expires.
        cloud_login_set("waiting",
            "Aguardando aprova\xc3\xa7\xc3\xa3o no celular (rede inst\xc3\xa1vel, tentando de novo)...");
        return 0;
    }
    cloud_tokens_t tok;
    cloud_tokens_load(&tok);   // preserve account/refresh
    if (http == 200 && cloud_tokens_from_reply(resp, &tok)) {
        cloud_fetch_account(&tok);
        cloud_tokens_save(&tok);
        char msg[512];
        snprintf(msg, sizeof(msg), "Google Drive conectado%s%s.",
                 tok.account[0] ? " como " : "", tok.account);
        cloud_login_set("done", msg);
        return 1;
    }
    char error[128] = "";
    cloud_json_string(resp, "error", error, sizeof(error));
    if (!strcmp(error, "authorization_pending")) return 0;
    if (!strcmp(error, "slow_down")) { *interval += 5; return 0; }
    if (!strcmp(error, "expired_token")) {
        cloud_login_set("error",
            "O c\xc3\xb3" "digo expirou. Toque em Conectar para gerar outro.");
        return -1;
    }
    if (!strcmp(error, "access_denied") || !strcmp(error, "authorization_declined")) {
        cloud_login_set("error", "A aprova\xc3\xa7\xc3\xa3o foi recusada no celular.");
        return -1;
    }
    char msg[512];
    snprintf(msg, sizeof(msg),
             "O login falhou (HTTP %ld%s%s). Toque em Conectar para tentar de novo.",
             http, error[0] ? ", " : "", error);
    cloud_login_set("error", msg);
    return -1;
}

static void *cloud_login_thread(void *argp) {
    (void)argp;
    cloud_config_t cfg;
    cloud_config_load(&cfg);

    char body[4096] = "";
    const char *url = "https://oauth2.googleapis.com/device/code";
    cloud_form_add(body, sizeof(body), "client_id", cfg.google_id);
    cloud_form_add(body, sizeof(body), "scope",
                   "openid email https://www.googleapis.com/auth/drive.file");
    static char resp[16384];
    long http = 0;
    CURLcode res = cloud_http(url, body, NULL, resp, sizeof(resp), &http);
    char device_code[1024] = "", user_code[64] = "", verify[256] = "";
    long interval = 5, expires_in = 900;
    if (res != CURLE_OK || http != 200 ||
        !cloud_json_string(resp, "device_code", device_code, sizeof(device_code)) ||
        !cloud_json_string(resp, "user_code", user_code, sizeof(user_code)) ||
        !(cloud_json_string(resp, "verification_url", verify, sizeof(verify)) ||
          cloud_json_string(resp, "verification_uri", verify, sizeof(verify)))) {
        char error[128] = "";
        if (res == CURLE_OK) cloud_json_string(resp, "error", error, sizeof(error));
        char msg[512];
        if (res != CURLE_OK)
            snprintf(msg, sizeof(msg),
                     "Sem conex\xc3\xa3o com o Google (curl %d). Confira a internet do PS5 e tente de novo.",
                     (int)res);
        else
            snprintf(msg, sizeof(msg),
                     "O Google recusou o in\xc3\xad" "cio do login (HTTP %ld%s%s).",
                     http,
                     error[0] ? ", " : "", error);
        cloud_login_set("error", msg);
        return NULL;
    }
    cloud_json_number(resp, "interval", &interval);
    cloud_json_number(resp, "expires_in", &expires_in);
    if (interval < 1) interval = 5;
    if (expires_in < 60) expires_in = 900;

    pthread_mutex_lock(&g_cloud_login_mtx);
    snprintf(g_login_state, sizeof(g_login_state), "waiting");
    snprintf(g_login_user_code, sizeof(g_login_user_code), "%s", user_code);
    snprintf(g_login_url, sizeof(g_login_url), "%s", verify);
    snprintf(g_login_message, sizeof(g_login_message),
             "Escaneie o QR com o celular, digite o c\xc3\xb3" "digo e aprove.");
    pthread_mutex_unlock(&g_cloud_login_mtx);

    time_t deadline = time(NULL) + expires_in;
    while (time(NULL) < deadline) {
        for (long s = 0; s < interval; s++) sleep(1);
        int r = cloud_login_poll_once(&cfg, device_code, &interval);
        if (r != 0) return NULL;
    }
    cloud_login_set("error",
        "O c\xc3\xb3" "digo expirou. Toque em Conectar para gerar outro.");
    return NULL;
}

// Starts a login. Returns NULL on success or a PT error message.
static const char *cloud_login_start(void) {
    cloud_config_t cfg;
    cloud_config_load(&cfg);
    if (cloud_is_placeholder(cfg.google_id) ||
        cloud_is_placeholder(cfg.google_secret))
        return "Aguardando registro do publicador: esta vers\xc3\xa3o ainda "
               "n\xc3\xa3o tem o aplicativo de login embutido.";
    pthread_mutex_lock(&g_cloud_login_mtx);
    int busy = !strcmp(g_login_state, "starting") ||
               !strcmp(g_login_state, "waiting");
    if (!busy) {
        snprintf(g_login_state, sizeof(g_login_state), "starting");
        snprintf(g_login_provider, sizeof(g_login_provider), "google");
        g_login_user_code[0] = '\0';
        g_login_url[0] = '\0';
        snprintf(g_login_message, sizeof(g_login_message),
                 "Pedindo c\xc3\xb3" "digo ao Google...");
    }
    pthread_mutex_unlock(&g_cloud_login_mtx);
    if (busy) return "J\xc3\xa1 existe um login em andamento.";
    pthread_t t;
    if (pthread_create(&t, NULL, cloud_login_thread, NULL)) {
        cloud_login_set("error", "N\xc3\xa3o foi poss\xc3\xadvel iniciar o login.");
        return NULL;
    }
    pthread_detach(t);
    return NULL;
}

static void cloud_logout(void) {
    unlink(CLOUD_GOOGLE_TOKENS);
    pthread_mutex_lock(&g_cloud_login_mtx);
    if (!strcmp(g_login_provider, "google") &&
        strcmp(g_login_state, "waiting") && strcmp(g_login_state, "starting")) {
        snprintf(g_login_state, sizeof(g_login_state), "idle");
        g_login_message[0] = '\0';
        g_login_user_code[0] = '\0';
        g_login_url[0] = '\0';
    }
    pthread_mutex_unlock(&g_cloud_login_mtx);
}

// Defined in cloudupload.h (stage 4).
static void cloud_sync_line(char *out, size_t cap);
static int cloud_sync_running(void);

// JSON status for the panel: auto-backup line, cloud sync line, the Google account, the
// login state machine and whether publisher IDs are embedded yet.
// Override values are echoed for the advanced form except the secret,
// which is only reported as set/not set.
static size_t cloud_status_json(char *out, size_t cap) {
    char auto_line[512] = "";
    cloud_auto_status(auto_line, sizeof(auto_line));
    cloud_config_t cfg, over;
    cloud_config_load(&cfg);
    cloud_config_overrides(&over);
    cloud_tokens_t gt;
    int g_conn = cloud_tokens_load(&gt);
    char ea[700], eg[400], ogi[400];
    cloud_json_escape_into(ea, sizeof(ea), auto_line);
    cloud_json_escape_into(eg, sizeof(eg), gt.account);
    cloud_json_escape_into(ogi, sizeof(ogi), over.google_id);
    pthread_mutex_lock(&g_cloud_login_mtx);
    char state[16], provider[16], code[64], url[256], msg[512];
    snprintf(state, sizeof(state), "%s", g_login_state);
    snprintf(provider, sizeof(provider), "%s", g_login_provider);
    snprintf(code, sizeof(code), "%s", g_login_user_code);
    snprintf(url, sizeof(url), "%s", g_login_url);
    snprintf(msg, sizeof(msg), "%s", g_login_message);
    pthread_mutex_unlock(&g_cloud_login_mtx);
    char emsg[800];
    cloud_json_escape_into(emsg, sizeof(emsg), msg);
    char sync_line[512] = "", esync[800];
    cloud_sync_line(sync_line, sizeof(sync_line));
    cloud_json_escape_into(esync, sizeof(esync), sync_line);
    int n = snprintf(out, cap,
        "{\"auto\":\"%s\",\"sync\":{\"running\":%s,\"line\":\"%s\"},"
        "\"google\":{\"ready\":%s,\"connected\":%s,\"account\":\"%s\"},"
        "\"login\":{\"state\":\"%s\",\"provider\":\"%s\","
        "\"user_code\":\"%s\",\"verification_url\":\"%s\",\"message\":\"%s\"},"
        "\"epoch\":%ld,\"tz_offset\":%ld,"
        "\"override\":{\"google_client_id\":\"%s\","
        "\"google_client_secret_set\":%s}}",
        ea, cloud_sync_running() ? "true" : "false", esync,
        (!cloud_is_placeholder(cfg.google_id) &&
         !cloud_is_placeholder(cfg.google_secret)) ? "true" : "false",
        g_conn ? "true" : "false", eg,
        state, provider, code, url, emsg,
        (long)time(NULL), cloud_tz_offset(),
        ogi, over.google_secret[0] ? "true" : "false");
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}
