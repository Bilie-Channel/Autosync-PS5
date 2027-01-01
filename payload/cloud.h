// Autosync PS5 — cloud sync additions.
// Stage 2: HTTPS reachability test. Stage 2.1 (v0.2): auto-backup
// on activation lives in autobackup.h. Stage 2.2 (v0.3): diagnostic
// build - Fernando's console reached Microsoft fine but Google's
// oauth2 host refused the connection in 147ms (curl 7), so the test
// probes every Google/Microsoft host the login+upload will need and
// retries connect failures forcing IPv4. Stage 2.3 (v0.4): his v0.3
// result showed accounts/www.google.com and Microsoft OK while every
// *.googleapis.com host failed curl 7 dual AND IPv4, i.e. selective
// DNS-level filtering of googleapis. The test now also resolves
// oauth2.googleapis.com via DNS-over-HTTPS (Cloudflare, then Google)
// and retries HTTPS with CURLOPT_RESOLVE pinning that IP, which keeps
// SNI/Host/CA validation intact while bypassing the local resolver.
// No trophy behavior here.

#include <curl/curl.h>
#include "ca_bundle.h"
#include "lang.h"   // g_cloud_ca_bundle / g_cloud_ca_bundle_len (pacbrew ca-bundle.crt)

#define AUTOSYNC_VERSION "1.6.4"
#define CLOUD_BUILD_NAME "Autosync PS5 v" AUTOSYNC_VERSION

// Identificacao embutida no ELF para os payload managers (pedido do
// Fernando: o nome tem que aparecer tambem no payload manager).
// O itsPLK ps5-payload-manager deriva nome/versao do nome do arquivo
// (padrao Nome_versao.elf, ja seguido: autosync_ps5_v1.6.4.elf) e
// verifica versao embutida no formato NOME_VER:X.Y.Z (convencao do
// PLDMGR_VER dele). Nao ha convencao de nota ELF no ps5-payload-sdk,
// entao gravamos as strings na secao .comment (sobrevive ao strip) e
// tambem como strings comuns pesquisaveis no binario.
__attribute__((section(".comment"), used))
static const char g_payload_ident[] =
    "Autosync PS5 v" AUTOSYNC_VERSION "\n"
    "AUTOSYNC_PS5_VER:" AUTOSYNC_VERSION "\n"
    "Payload: Autosync PS5\n"
    "Version: v" AUTOSYNC_VERSION "\n"
    "Author: Bilie\n"
    "Description: Backup automatico de trofeus e saves do PS5 para o Google Drive\n";
__attribute__((used))
static const char g_payload_name_ver[] = "Autosync PS5 v" AUTOSYNC_VERSION " AUTOSYNC_PS5_VER:" AUTOSYNC_VERSION;

// Fuso do console: o navegador do PS5 reporta UTC no JavaScript, entao
// o painel recebe epoch + offset local do servidor e formata todos os
// horarios na hora local do console (igual as linhas de status, que ja
// usam localtime_r). Arquivos de log em disco seguem em UTC explicito.
static long cloud_tz_offset(void) {
    // tm_gmtoff pode vir zerado no PS5 mesmo com localtime certo:
    // deriva o offset comparando os campos UTC interpretados como
    // hora local com o epoch real.
    time_t now = time(NULL); struct tm lt, gt;
    localtime_r(&now, &lt);
    if (lt.tm_gmtoff) return (long)lt.tm_gmtoff;
    gmtime_r(&now, &gt);
    gt.tm_isdst = -1;
    time_t as_local = mktime(&gt);
    return as_local == (time_t)-1 ? 0 : (long)(now - as_local);
}

// ---------- nome legivel dos zips de backup (v1.6) ----------
// Formato aprovado: "Nome do jogo - PPSA01467 - 2026-12-31 - 18h29 - save.zip"
// (trofeus: "... - troféus.zip"; seguranca: "... - save - segurança.zip").
// Acentos ficam; so caracteres invalidos em nome de arquivo saem.
// Nomes antigos continuam reconhecidos pelos chamadores (compatibilidade).
static void backup_sanitize_game(const char *game, const char *fallback,
                                 char *out, size_t cap) {
    const unsigned char *src = (const unsigned char *)(game && game[0] ? game : fallback);
    size_t o = 0;
    int pending_space = 0;
    if (!src) src = (const unsigned char *)"Jogo";
    for (size_t i = 0; src[i] && o + 1 < cap && o < 96; i++) {
        unsigned char c = src[i];
        if (c < 0x20 || c == 0x7f || strchr("/\\:*?\"<>|", c)) c = ' ';
        if (c == ' ' || c == '\t') { pending_space = o > 0; continue; }
        if (pending_space && o + 1 < cap) out[o++] = ' ';
        pending_space = 0;
        // Nao corta no meio de um caractere UTF-8 (acentos preservados).
        size_t n = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 :
                   (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 1;
        if (o + n >= cap || o + n > 96) break;
        for (size_t k = 0; k < n && src[i + k]; k++) out[o++] = (char)src[i + k];
        i += n - 1;
    }
    while (o && (out[o - 1] == ' ' || out[o - 1] == '.')) o--;
    out[o] = '\0';
    if (!o) snprintf(out, cap, "%s", fallback && fallback[0] ? fallback : "Jogo");
}

static char g_safety_suffix[40];
static const char *safety_suffix(void) {
    snprintf(g_safety_suffix, sizeof(g_safety_suffix), " - %s", kind_word_safety());
    return g_safety_suffix;
}
static void backup_zip_name(const char *game, const char *code,
                            long epoch, const char *kind, int safety,
                            int with_seconds, char *out, size_t cap) {
    char clean[128];
    backup_sanitize_game(game, code, clean, sizeof(clean));
    time_t when = epoch > 0 ? (time_t)epoch : time(NULL);
    struct tm tmv;
    localtime_r(&when, &tmv);
    if (with_seconds)
        snprintf(out, cap, "%s - %s - %04d-%02d-%02d - %02dh%02dm%02d - %s%s.zip",
                 clean, code && code[0] ? code : "PS5",
                 tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                 tmv.tm_hour, tmv.tm_min, tmv.tm_sec,
                 kind, safety ? safety_suffix() : "");
    else
        snprintf(out, cap, "%s - %s - %04d-%02d-%02d - %02dh%02d - %s%s.zip",
                 clean, code && code[0] ? code : "PS5",
                 tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                 tmv.tm_hour, tmv.tm_min,
                 kind, safety ? safety_suffix() : "");
}

// Reconhece o formato novo e extrai codigo/tipo. O nome do jogo pode
// conter " - ", entao procura o padrao completo codigo+data+hora+tipo.
static int backup_parse_new_name(const char *name, char *code_out,
                                 size_t code_cap, int *is_save,
                                 int *is_safety) {
    if (code_out && code_cap) code_out[0] = '\0';
    if (is_save) *is_save = 0;
    if (is_safety) *is_safety = 0;
    if (!name) return 0;
    size_t len = strlen(name);
    if (len <= 4 || strcmp(name + len - 4, ".zip")) return 0;
    for (const char *p = name; (p = strstr(p, " - ")) != NULL; p += 3) {
        const char *code = p + 3;
        // PPSA01467 / CUSA01467 / NPWR20813_00 (fallback sem title id)
        size_t cl = 0;
        while (code[cl] && ((code[cl] >= 'A' && code[cl] <= 'Z') ||
               (code[cl] >= '0' && code[cl] <= '9') || code[cl] == '_')) cl++;
        if (!(cl == 9 || cl == 12)) continue;
        const char *d = code + cl;
        if (strncmp(d, " - ", 3)) continue;
        d += 3;
        // YYYY-MM-DD - HHhMM[mSS] - save|troféus[ - segurança].zip
        int digits = 1;
        for (int i = 0; i < 10; i++) {
            if (i == 4 || i == 7) { if (d[i] != '-') digits = 0; }
            else if (!isdigit((unsigned char)d[i])) digits = 0;
        }
        if (!digits || strncmp(d + 10, " - ", 3)) continue;
        const char *t = d + 13;
        if (!isdigit((unsigned char)t[0]) || !isdigit((unsigned char)t[1]) ||
            t[2] != 'h' || !isdigit((unsigned char)t[3]) ||
            !isdigit((unsigned char)t[4])) continue;
        const char *rest = t + 5;
        if (rest[0] == 'm' && isdigit((unsigned char)rest[1]) &&
            isdigit((unsigned char)rest[2])) rest += 3;
        if (strncmp(rest, " - ", 3)) continue;
        rest += 3;
        const char *suffix = NULL;
        int save = 0, safety = 0;
        if (!strcmp(rest, "save.zip") || !strcmp(rest, "guardado.zip") || !strcmp(rest, "sauvegarde.zip") ||
            !strcmp(rest, "Speicherstand.zip") || !strcmp(rest, "salvataggio.zip") ||
            !strcmp(rest, "\xe3\x82\xbb\xe3\x83\xbc\xe3\x83\x96.zip") ||
            !strcmp(rest, "حفظ.zip")) save = 1;
        else if (!strcmp(rest, "save - seguran\xc3\xa7" "a.zip") ||
                 !strcmp(rest, "save - safety.zip") ||
                 !strcmp(rest, "guardado - seguridad.zip") ||
                 !strcmp(rest, "sauvegarde - s\xc3\xa9" "curit\xc3\xa9.zip") ||
                 !strcmp(rest, "Speicherstand - Sicherheit.zip") ||
                 !strcmp(rest, "salvataggio - sicurezza.zip") ||
                 !strcmp(rest, "\xe3\x82\xbb\xe3\x83\xbc\xe3\x83\x96 - \xe5\xae\x89\xe5\x85\xa8.zip") ||
                 !strcmp(rest, "حفظ - أمان.zip")) {
            save = 1; safety = 1;
        } else if (!strcmp(rest, "trof\xc3\xa9" "us.zip") ||
                   !strcmp(rest, "trophies.zip") ||
                   !strcmp(rest, "trofeos.zip") ||
                   !strcmp(rest, "troph\xc3\xa9" "es.zip") ||
                   !strcmp(rest, "Troph\xc3\xa4" "en.zip") ||
                   !strcmp(rest, "trofei.zip") ||
                   !strcmp(rest, "\xe3\x83\x88\xe3\x83\xad\xe3\x83\x95\xe3\x82\xa3\xe3\x83\xbc.zip") ||
                   !strcmp(rest, "جوائز.zip")) save = 0;
        else continue;
        (void)suffix;
        if (code_out && code_cap) {
            size_t n = cl < code_cap - 1 ? cl : code_cap - 1;
            memcpy(code_out, code, n); code_out[n] = '\0';
        }
        if (is_save) *is_save = save;
        if (is_safety) *is_safety = safety;
        return 1;
    }
    return 0;
}

#define CLOUD_CONSOLE_CA "/system/common/cert/CA_LIST.cer"

static pthread_mutex_t g_cloud_mtx = PTHREAD_MUTEX_INITIALIZER;
static int g_cloud_curl_ready = 0;

static size_t cloud_sink(void *ptr, size_t size, size_t nmemb, void *userdata) {
    (void)ptr; (void)userdata;
    return size * nmemb;
}

// Bounded response capture for the small DoH JSON replies. Overflow is
// truncated (and flagged) rather than failing the transfer: the first
// A record sits near the top of the answer.
typedef struct {
    char *buf;
    size_t cap;
    size_t len;
    int truncated;
} cloud_capture_t;

static size_t cloud_capture(void *ptr, size_t size, size_t nmemb, void *userdata) {
    cloud_capture_t *c = (cloud_capture_t *)userdata;
    size_t n = size * nmemb;
    if (c && c->buf && c->cap > 0) {
        size_t room = (c->len < c->cap - 1) ? (c->cap - 1 - c->len) : 0;
        size_t take = n < room ? n : room;
        if (take) memcpy(c->buf + c->len, ptr, take);
        c->len += take;
        c->buf[c->len] = '\0';
        if (take < n) c->truncated = 1;
    }
    return n;
}

typedef struct {
    CURLcode res;
    long http;
    double secs;
    char ip[64];               // primary IP curl connected to, if any
    char location[1024];       // Location response header, if any
    char err[CURL_ERROR_SIZE];
} cloud_try_t;

// Captures the Location header (Drive resumable-upload session URI).
static size_t cloud_header_location(void *ptr, size_t size, size_t nmemb,
                                    void *userdata) {
    size_t n = size * nmemb;
    cloud_try_t *t = (cloud_try_t *)userdata;
    const char *line = (const char *)ptr;
    if (t && n > 9 && !strncasecmp(line, "Location:", 9)) {
        const char *v = line + 9;
        while (v < line + n && (*v == ' ' || *v == '\t')) v++;
        size_t len = (size_t)(line + n - v);
        while (len && (v[len - 1] == '\r' || v[len - 1] == '\n' ||
                       v[len - 1] == ' ' || v[len - 1] == '\t')) len--;
        if (len >= sizeof(t->location)) len = sizeof(t->location) - 1;
        memcpy(t->location, v, len);
        t->location[len] = '\0';
    }
    return n;
}

// One HTTPS GET. ca_embedded=0 uses the console CA list file,
// ca_embedded=1 uses the CA bundle embedded in this ELF.
// force_ipv4=1 pins DNS resolution to IPv4 (CURLOPT_IPRESOLVE_V4).
// resolve_entry (optional) is one CURLOPT_RESOLVE entry
// "host:443:ip": curl connects to that IP but SNI, Host and CA
// validation still use the host name. accept_json adds the DoH
// Accept header; capture (optional) collects the response body.
// Progresso do upload em fluxo (saves): um job por vez, ponteiro
// global basta. done/total em bytes.
typedef void (*cloud_progress_cb)(unsigned long long done,
                                  unsigned long long total);
static cloud_progress_cb g_cloud_upload_progress = NULL;
static int cloud_xferinfo(void *clientp, curl_off_t dltotal,
                          curl_off_t dlnow, curl_off_t ultotal,
                          curl_off_t ulnow) {
    (void)clientp; (void)dltotal; (void)dlnow;
    if (g_cloud_upload_progress && ultotal > 0)
        g_cloud_upload_progress((unsigned long long)ulnow,
                                (unsigned long long)ultotal);
    return 0;
}

static cloud_try_t cloud_try_req(const char *url, int ca_embedded, int force_ipv4,
                                 const char *resolve_entry, int accept_json,
                                 cloud_capture_t *capture,
                                 const char *method, const void *body,
                                 size_t body_len, const char *content_type,
                                 const char *bearer, long timeout_secs,
                                 FILE *upload_file) {
    cloud_try_t t;
    memset(&t, 0, sizeof(t));
    t.res = CURLE_FAILED_INIT;
    CURL *curl = curl_easy_init();
    if (!curl) { snprintf(t.err, sizeof(t.err), "curl_easy_init falhou"); return t; }
    struct curl_slist *headers = NULL;
    struct curl_slist *resolve = NULL;
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_secs > 0 ? timeout_secs : 10L);
    if (upload_file) {
        // Upload parado nao pode segurar o job: <1 KB/s por 60 s aborta.
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 60L);
        if (g_cloud_upload_progress) {
            curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION,
                             cloud_xferinfo);
        }
    }
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, cloud_header_location);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &t);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    if (capture) {
        capture->len = 0;
        capture->truncated = 0;
        if (capture->buf && capture->cap > 0) capture->buf[0] = '\0';
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, cloud_capture);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, capture);
    } else {
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, cloud_sink);
    }
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, t.err);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "AutosyncPS5/" AUTOSYNC_VERSION " (PS5 payload)");
    if (force_ipv4)
        curl_easy_setopt(curl, CURLOPT_IPRESOLVE, CURL_IPRESOLVE_V4);
    if (accept_json)
        headers = curl_slist_append(headers, "Accept: application/dns-json");
    if (method && strcmp(method, "GET")) {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method);
        if (upload_file) {
            // v1.1: streaming upload (save zips can be hundreds of MB;
            // never held in memory). body_len is the file size.
            curl_easy_setopt(curl, CURLOPT_UPLOAD, 1L);
            curl_easy_setopt(curl, CURLOPT_READFUNCTION, fread);
            curl_easy_setopt(curl, CURLOPT_READDATA, upload_file);
            curl_easy_setopt(curl, CURLOPT_INFILESIZE_LARGE,
                             (curl_off_t)body_len);
        } else if (body) {
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE,
                             (curl_off_t)body_len);
        } else {
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, 0L);
        }
        if (content_type) {
            char ct[256];
            snprintf(ct, sizeof(ct), "Content-Type: %s", content_type);
            headers = curl_slist_append(headers, ct);
        }
    }
    if (bearer && bearer[0]) {
        char auth[4200];
        snprintf(auth, sizeof(auth), "Authorization: Bearer %s", bearer);
        headers = curl_slist_append(headers, auth);
    }
    if (headers) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    if (resolve_entry && resolve_entry[0]) {
        resolve = curl_slist_append(resolve, resolve_entry);
        if (resolve) curl_easy_setopt(curl, CURLOPT_RESOLVE, resolve);
    }
    if (ca_embedded) {
        struct curl_blob blob;
        blob.data = (void *)g_cloud_ca_bundle;
        blob.len = g_cloud_ca_bundle_len;
        blob.flags = CURL_BLOB_COPY;
        curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &blob);
    } else {
        curl_easy_setopt(curl, CURLOPT_CAINFO, CLOUD_CONSOLE_CA);
    }
    t.res = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &t.http);
    curl_easy_getinfo(curl, CURLINFO_TOTAL_TIME, &t.secs);
    char *primary_ip = NULL;
    curl_easy_getinfo(curl, CURLINFO_PRIMARY_IP, &primary_ip);
    if (primary_ip) snprintf(t.ip, sizeof(t.ip), "%s", primary_ip);
    curl_easy_cleanup(curl);
    if (headers) curl_slist_free_all(headers);
    if (resolve) curl_slist_free_all(resolve);
    if (!t.err[0]) snprintf(t.err, sizeof(t.err), "%s", curl_easy_strerror(t.res));
    return t;
}

static int cloud_is_ca_error(CURLcode res) {
    return res == CURLE_SSL_CACERT_BADFILE   // 77: CA file unreadable/bad format
        || res == CURLE_SSL_CACERT           // 60: peer cert not trusted
        || res == CURLE_SSL_CERTPROBLEM;     // 58: local cert problem
}

// Formats one attempt: "OK, HTTP 302, IP 1.2.3.4, CA do console, 0.77s"
// or "FALHOU, curl 7 (msg), CA do console, 0.15s".
static void cloud_format_try(char *buf, size_t cap, const cloud_try_t *t,
                             const char *ca) {
    if (t->res == CURLE_OK)
        snprintf(buf, cap, "OK, HTTP %ld, IP %s, %s, %.2fs",
                 t->http, t->ip[0] ? t->ip : "?", ca, t->secs);
    else
        snprintf(buf, cap, "FALHOU, curl %d (%s), %s, %.2fs",
                 (int)t->res, t->err, ca, t->secs);
}

// One attempt with the console CA, falling back to the embedded bundle
// on CA errors. *ca_out names the CA source the result came from and
// *embedded_out says whether the embedded bundle was the one used.
static cloud_try_t cloud_try_ca_req(const char *url, int force_ipv4,
                                  const char *resolve_entry, int accept_json,
                                  cloud_capture_t *capture,
                                  const char *method, const void *body,
                                  size_t body_len, const char *content_type,
                                  const char *bearer, long timeout_secs,
                                  FILE *upload_file,
                                  const char **ca_out, int *embedded_out,
                                  char *note, size_t note_cap) {
    cloud_try_t t = cloud_try_req(url, 0, force_ipv4, resolve_entry,
                                  accept_json, capture, method, body,
                                  body_len, content_type, bearer, timeout_secs,
                                  upload_file);
    *ca_out = "CA do console";
    *embedded_out = 0;
    if (t.res != CURLE_OK && cloud_is_ca_error(t.res)) {
        snprintf(note, note_cap, " [CA do console falhou: curl %d %s]",
                 (int)t.res, t.err);
        t = cloud_try_req(url, 1, force_ipv4, resolve_entry,
                          accept_json, capture, method, body,
                          body_len, content_type, bearer, timeout_secs,
                          upload_file);
        *ca_out = "CA embutido no ELF";
        *embedded_out = 1;
    }
    return t;
}

static cloud_try_t cloud_try_ca_full(const char *url, int force_ipv4,
                                   const char *resolve_entry, int accept_json,
                                   cloud_capture_t *capture,
                                   const char *post_fields, const char *bearer,
                                   const char **ca_out, int *embedded_out,
                                   char *note, size_t note_cap) {
    return cloud_try_ca_req(url, force_ipv4, resolve_entry, accept_json,
                            capture, post_fields ? "POST" : NULL, post_fields,
                            post_fields ? strlen(post_fields) : 0,
                            post_fields ? "application/x-www-form-urlencoded" : NULL,
                            bearer, 10, NULL, ca_out, embedded_out, note, note_cap);
}

static cloud_try_t cloud_try_ca_ex(const char *url, int force_ipv4,
                                   const char *resolve_entry, int accept_json,
                                   cloud_capture_t *capture,
                                   const char **ca_out, int *embedded_out,
                                   char *note, size_t note_cap) {
    return cloud_try_ca_full(url, force_ipv4, resolve_entry, accept_json,
                             capture, NULL, NULL, ca_out, embedded_out,
                             note, note_cap);
}

static cloud_try_t cloud_try_ca(const char *url, int force_ipv4,
                                const char **ca_out, int *embedded_out,
                                char *note, size_t note_cap) {
    return cloud_try_ca_ex(url, force_ipv4, NULL, 0, NULL,
                           ca_out, embedded_out, note, note_cap);
}

// Appends one host's result line. Any HTTP status means DNS+TLS worked.
// A connect failure (curl 7, refused/unreachable before TLS) is retried
// forcing IPv4, and both attempts are reported on the same line: if the
// IPv4 retry works, the console's IPv6 path is the problem.
static size_t cloud_test_host(char *out, size_t cap, size_t o,
                              const char *label, const char *url) {
    const char *ca;
    int embedded;
    char note[320] = "";
    cloud_try_t t = cloud_try_ca(url, 0, &ca, &embedded, note, sizeof(note));
    char first[640];
    cloud_format_try(first, sizeof(first), &t, ca);
    if (t.res == CURLE_COULDNT_CONNECT) {
        const char *ca4;
        int embedded4;
        char note4[320] = "";
        cloud_try_t t4 = cloud_try_ca(url, 1, &ca4, &embedded4,
                                      note4, sizeof(note4));
        char second[640];
        cloud_format_try(second, sizeof(second), &t4, ca4);
        o += snprintf(out + o, cap - o,
                      "%s: FALHOU dual/IPv6 curl %d (%s), %.2fs; IPv4: %s%s%s\n",
                      label, (int)t.res, t.err, t.secs, second, note, note4);
    } else {
        o += snprintf(out + o, cap - o, "%s: %s%s\n", label, first, note);
    }
    (void)embedded;
    return o;
}

// ---- DNS-over-HTTPS + pinned resolution (v0.4) ----
// The local resolver appears to filter *.googleapis.com. DoH asks
// Cloudflare/Google over HTTPS (hosts the console can reach) for the
// real A record, then CURLOPT_RESOLVE pins host:443 to that IP.

static int cloud_ipv4_valid(const char *s) {
    if (!s || !*s) return 0;
    for (int part = 0; part < 4; part++) {
        if (!isdigit((unsigned char)*s)) return 0;
        int value = 0, digits = 0;
        while (isdigit((unsigned char)*s)) {
            value = value * 10 + (*s - '0');
            if (value > 255 || ++digits > 3) return 0;
            s++;
        }
        if (part < 3) {
            if (*s != '.') return 0;
            s++;
        }
    }
    return *s == '\0';
}

static const char *cloud_find_in(const char *start, const char *end,
                                 const char *needle) {
    size_t n = strlen(needle);
    if (!start || !end || end < start || (size_t)(end - start) < n) return NULL;
    for (const char *p = start; p + n <= end; p++)
        if (!memcmp(p, needle, n)) return p;
    return NULL;
}

// First A record (type 1, dotted-quad data) in a dns-json reply.
// CNAME answers (type 5, hostname data) are skipped. Returns 1 and
// copies the IP on success.
static int cloud_doh_first_a(const char *json, char *ip, size_t cap) {
    if (!json || !ip || cap == 0) return 0;
    const char *answer = strstr(json, "\"Answer\"");
    if (!answer) return 0;
    const char *p = answer;
    while ((p = strchr(p, '{')) != NULL) {
        const char *close = strchr(p, '}');
        if (!close) return 0;
        const char *type = cloud_find_in(p, close, "\"type\"");
        const char *data = cloud_find_in(p, close, "\"data\"");
        if (type && data) {
            const char *colon = cloud_find_in(type, close, ":");
            long rtype = colon ? strtol(colon + 1, NULL, 10) : -1;
            const char *dcolon = cloud_find_in(data, close, ":");
            const char *quote = dcolon ? cloud_find_in(dcolon, close, "\"") : NULL;
            if (rtype == 1 && quote) {
                const char *endq = cloud_find_in(quote + 1, close, "\"");
                if (endq && (size_t)(endq - quote - 1) < cap) {
                    char candidate[64];
                    size_t len = (size_t)(endq - quote - 1);
                    if (len < sizeof(candidate)) {
                        memcpy(candidate, quote + 1, len);
                        candidate[len] = '\0';
                        if (cloud_ipv4_valid(candidate)) {
                            snprintf(ip, cap, "%s", candidate);
                            return 1;
                        }
                    }
                }
            }
        }
        p = close + 1;
    }
    return 0;
}

// Builds one CURLOPT_RESOLVE entry "host:443:ip". Returns 1 on success.
static int cloud_build_resolve_entry(const char *host, const char *ip,
                                     char *buf, size_t cap) {
    if (!host || !host[0] || !cloud_ipv4_valid(ip) || !buf || cap == 0)
        return 0;
    int n = snprintf(buf, cap, "%s:443:%s", host, ip);
    return n > 0 && (size_t)n < cap;
}

// Resolves host's A record via DoH: Cloudflare first, Google second.
// On success returns 1 with ip/source filled; detail always describes
// any provider that failed before the one that worked (or all of them).
#ifdef CLOUD_TEST_MOCK_DOH
static int cloud_doh_lookup(const char *host, char *ip, size_t ip_cap,
                            const char **source,
                            char *detail, size_t detail_cap);
#else
static int cloud_doh_lookup(const char *host, char *ip, size_t ip_cap,
                            const char **source,
                            char *detail, size_t detail_cap) {
    static const struct { const char *name, *url_fmt; } providers[] = {
        { "Cloudflare",
          "https://cloudflare-dns.com/dns-query?name=%s&type=A" },
        { "Google", "https://dns.google/resolve?name=%s&type=A" },
    };
    char body[4096];
    size_t d = 0;
    if (detail_cap) detail[0] = '\0';
    for (size_t i = 0; i < sizeof(providers) / sizeof(providers[0]); i++) {
        char url[256];
        snprintf(url, sizeof(url), providers[i].url_fmt, host);
        cloud_capture_t capture = { body, sizeof(body), 0, 0 };
        const char *ca;
        int embedded;
        char note[320] = "";
        cloud_try_t t = cloud_try_ca_ex(url, 0, NULL, 1, &capture,
                                        &ca, &embedded, note, sizeof(note));
        (void)embedded;
        if (t.res == CURLE_OK && t.http == 200 &&
            cloud_doh_first_a(body, ip, ip_cap)) {
            *source = providers[i].name;
            return 1;
        }
        if (d < detail_cap) {
            if (t.res != CURLE_OK)
                d += snprintf(detail + d, detail_cap - d,
                              "DoH %s FALHOU curl %d (%s), %s, %.2fs%s; ",
                              providers[i].name, (int)t.res, t.err, ca,
                              t.secs, note);
            else
                d += snprintf(detail + d, detail_cap - d,
                              "DoH %s HTTP %ld sem registro A%s%s; ",
                              providers[i].name, t.http,
                              capture.truncated ? " (resposta truncada)" : "",
                              note);
        }
    }
    return 0;
}
#endif

// One DoH+pin probe line for host. Returns 1 when the pinned HTTPS
// request completed (any HTTP status): production can then use DoH
// resolution for *.googleapis.com with no network change by Fernando.
static int cloud_test_doh_host(char *out, size_t cap, size_t *o,
                               const char *host) {
    char ip[64] = "";
    const char *source = NULL;
    char detail[900] = "";
    if (!cloud_doh_lookup(host, ip, sizeof(ip), &source,
                          detail, sizeof(detail))) {
        size_t len = strlen(detail);
        while (len > 0 && (detail[len - 1] == ' ' || detail[len - 1] == ';'))
            detail[--len] = '\0';
        *o += snprintf(out + *o, cap - *o,
                       "DoH+pin (%s): nenhum DoH entregou IP. %s\n",
                       host, detail);
        return 0;
    }
    char entry[160];
    if (!cloud_build_resolve_entry(host, ip, entry, sizeof(entry))) {
        *o += snprintf(out + *o, cap - *o,
                       "DoH+pin (%s): DoH %s resolveu IP invalido '%s'. %s\n",
                       host, source, ip, detail);
        return 0;
    }
    char url[192];
    snprintf(url, sizeof(url), "https://%s/", host);
    const char *ca;
    int embedded;
    char note[320] = "";
    cloud_try_t t = cloud_try_ca_ex(url, 1, entry, 0, NULL,
                                    &ca, &embedded, note, sizeof(note));
    (void)embedded;
    char attempt[640];
    cloud_format_try(attempt, sizeof(attempt), &t, ca);
    char prior[920] = "";
    if (detail[0]) {
        size_t len = strlen(detail);
        while (len > 0 && (detail[len - 1] == ' ' || detail[len - 1] == ';'))
            detail[--len] = '\0';
        snprintf(prior, sizeof(prior), " [%s]", detail);
    }
    *o += snprintf(out + *o, cap - *o,
                   "DoH+pin (%s): DoH %s resolveu %s; pin %s%s%s\n",
                   host, source, ip, attempt, note, prior);
    return t.res == CURLE_OK;
}

// Fills out with the plain-text result shown in the panel. Serialized so
// double taps cannot run two tests at once. Seven hosts, then the
// DoH+pin probe for oauth2.googleapis.com (and drive.googleapis.com
// when the oauth2 pin works). A blocked host fails fast (curl 7) or
// hits the 5s connect / 10s total timeouts, and a curl 7 adds one
// IPv4 retry, so worst case is minutes only if every host silently
// drops packets.
static size_t cloud_test(char *out, size_t cap) {
    pthread_mutex_lock(&g_cloud_mtx);
    if (!g_cloud_curl_ready) {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        g_cloud_curl_ready = 1;
    }
    static const struct { const char *label, *url; } hosts[] = {
        { "Google (oauth2.googleapis.com)",   "https://oauth2.googleapis.com/" },
        { "Google (accounts.google.com)",     "https://accounts.google.com/" },
        { "Google (www.googleapis.com)",      "https://www.googleapis.com/" },
        { "Google (drive.googleapis.com)",    "https://drive.googleapis.com/" },
        { "Google (www.google.com)",          "https://www.google.com/" },
    };
    size_t o = 0;
    o += snprintf(out + o, cap - o, "%s - teste de HTTPS\n", CLOUD_BUILD_NAME);
    for (size_t i = 0; i < sizeof(hosts) / sizeof(hosts[0]); i++)
        o = cloud_test_host(out, cap, o, hosts[i].label, hosts[i].url);
    o += snprintf(out + o, cap - o,
        "DoH+pin: resolve via DNS-over-HTTPS e fixa o IP, contornando o DNS local.\n");
    if (cloud_test_doh_host(out, cap, &o, "oauth2.googleapis.com"))
        cloud_test_doh_host(out, cap, &o, "drive.googleapis.com");
    o += snprintf(out + o, cap - o,
        "Qualquer HTTP (404, 400...) significa que DNS e TLS funcionaram. "
        "DoH+pin OK = da para usar esse caminho no login/upload do Google.\n");
    pthread_mutex_unlock(&g_cloud_mtx);
    return o;
}

// ---- Stage 3 (v0.5): cloud HTTP helper + JSON/form helpers ----
// Stage 4 (v0.6): cloud_http_ex adds method/binary body/content-type/
// timeout/Location capture for Drive+Graph uploads.

static void cloud_curl_ensure(void) {
    pthread_mutex_lock(&g_cloud_mtx);
    if (!g_cloud_curl_ready) {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        g_cloud_curl_ready = 1;
    }
    pthread_mutex_unlock(&g_cloud_mtx);
}

// Host part of an https:// URL into out. Returns 1 on success.
static int cloud_url_host(const char *url, char *out, size_t cap) {
    const char *p = strstr(url, "://");
    if (!p) return 0;
    p += 3;
    size_t n = strcspn(p, "/:?#");
    if (n == 0 || n >= cap) return 0;
    memcpy(out, p, n);
    out[n] = '\0';
    return 1;
}

static int cloud_host_is_googleapis(const char *host) {
    static const char suffix[] = ".googleapis.com";
    size_t hl = strlen(host), sl = sizeof(suffix) - 1;
    return hl > sl && !strcmp(host + hl - sl, suffix);
}

// DoH resolution cache for *.googleapis.com (the local resolver
// filters them; proven on Fernando's console in v0.4).
#define CLOUD_DOH_CACHE_N 8
#define CLOUD_DOH_TTL_SECS 300
typedef struct {
    char host[128];
    char ip[64];
    time_t expires;
} cloud_doh_entry_t;
static cloud_doh_entry_t g_cloud_doh_cache[CLOUD_DOH_CACHE_N];
static pthread_mutex_t g_cloud_doh_mtx = PTHREAD_MUTEX_INITIALIZER;

// Resolve entry "host:443:ip" for a googleapis host, from cache or a
// fresh DoH lookup. Returns 1 when entry is filled. A failed lookup
// returns 0 and the caller falls back to normal DNS (which the local
// filter will likely refuse, surfacing as a clear curl 7).
static int cloud_googleapis_entry(const char *host, char *entry, size_t cap) {
    pthread_mutex_lock(&g_cloud_doh_mtx);
    time_t now = time(NULL);
    cloud_doh_entry_t *slot = NULL, *oldest = NULL;
    for (int i = 0; i < CLOUD_DOH_CACHE_N; i++) {
        cloud_doh_entry_t *e = &g_cloud_doh_cache[i];
        if (e->host[0] && !strcmp(e->host, host)) {
            if (now < e->expires) {
                int ok = cloud_build_resolve_entry(host, e->ip, entry, cap);
                pthread_mutex_unlock(&g_cloud_doh_mtx);
                return ok;
            }
            slot = e;   // expired entry for this host: refresh in place
            break;
        }
        if (!e->host[0] && !slot) slot = e;
        if (!oldest || e->expires < oldest->expires) oldest = e;
    }
    if (!slot) slot = oldest;
    char ip[64] = "";
    const char *source = NULL;
    char detail[256] = "";
    int ok = cloud_doh_lookup(host, ip, sizeof(ip), &source,
                              detail, sizeof(detail));
    (void)source; (void)detail;
    if (ok && slot) {
        snprintf(slot->host, sizeof(slot->host), "%s", host);
        snprintf(slot->ip, sizeof(slot->ip), "%s", ip);
        slot->expires = now + CLOUD_DOH_TTL_SECS;
        ok = cloud_build_resolve_entry(host, ip, entry, cap);
    }
    pthread_mutex_unlock(&g_cloud_doh_mtx);
    return ok;
}

// One cloud HTTP request: GET when post_fields is NULL, form POST
// otherwise; bearer adds an Authorization header. *.googleapis.com
// goes through DoH+pin, everything else normal DNS. Console CA with
// embedded-bundle fallback. Body captured into resp (truncated at
// cap-1). Returns the curl code; *http_out gets the HTTP status.
// Never logs bodies, so secrets/tokens in them stay off disk.
#ifdef CLOUD_TEST_MOCK_HTTP
static CURLcode cloud_http_ex(const char *url, const char *method,
                              const void *body, size_t body_len,
                              const char *content_type, const char *bearer,
                              char *resp, size_t resp_cap, long *http_out,
                              char *location_out, size_t location_cap,
                              long timeout_secs);
#else
static CURLcode cloud_http_ex(const char *url, const char *method,
                              const void *body, size_t body_len,
                              const char *content_type, const char *bearer,
                              char *resp, size_t resp_cap, long *http_out,
                              char *location_out, size_t location_cap,
                              long timeout_secs) {
    cloud_curl_ensure();
    char host[128] = "";
    char entry[192] = "";
    const char *resolve_entry = NULL;
    int force_ipv4 = 0;
    if (cloud_url_host(url, host, sizeof(host)) &&
        cloud_host_is_googleapis(host) &&
        cloud_googleapis_entry(host, entry, sizeof(entry))) {
        resolve_entry = entry;
        force_ipv4 = 1;   // pinned entry is an A record
    }
    cloud_capture_t capture = { resp, resp_cap, 0, 0 };
    const char *ca;
    int embedded;
    char note[320] = "";
    cloud_try_t t = cloud_try_ca_req(url, force_ipv4, resolve_entry, 0,
                                     resp ? &capture : NULL,
                                     method, body, body_len, content_type,
                                     bearer, timeout_secs, NULL,
                                     &ca, &embedded, note, sizeof(note));
    (void)ca; (void)embedded; (void)note;
    if (http_out) *http_out = t.http;
    if (location_out && location_cap)
        snprintf(location_out, location_cap, "%s", t.location);
    return t.res;
}
#endif

static CURLcode cloud_http(const char *url, const char *post_fields,
                           const char *bearer,
                           char *resp, size_t resp_cap, long *http_out) {
    return cloud_http_ex(url, post_fields ? "POST" : NULL, post_fields,
                         post_fields ? strlen(post_fields) : 0,
                         post_fields ? "application/x-www-form-urlencoded" : NULL,
                         bearer, resp, resp_cap, http_out, NULL, 0, 30);
}


// v1.1: PUT a file from disk, streamed by libcurl (save backups).
// Same DoH+pin and CA handling as cloud_http_ex; no in-memory cap.
#ifdef CLOUD_TEST_MOCK_HTTP
static CURLcode cloud_http_ex_file(const char *url, FILE *file,
                                   unsigned long long file_len,
                                   const char *content_type,
                                   const char *bearer,
                                   char *resp, size_t resp_cap,
                                   long *http_out, long timeout_secs);
static CURLcode cloud_http_ex_file_progress(
                                   const char *url, FILE *file,
                                   unsigned long long file_len,
                                   const char *content_type,
                                   const char *bearer,
                                   char *resp, size_t resp_cap,
                                   long *http_out, long timeout_secs,
                                   cloud_progress_cb progress) {
    (void)progress;
    return cloud_http_ex_file(url, file, file_len, content_type, bearer,
                              resp, resp_cap, http_out, timeout_secs);
}
#else
static CURLcode cloud_http_ex_file(const char *url, FILE *file,
                                   unsigned long long file_len,
                                   const char *content_type,
                                   const char *bearer,
                                   char *resp, size_t resp_cap,
                                   long *http_out, long timeout_secs) {
    cloud_curl_ensure();
    char host[128] = "";
    char entry[192] = "";
    const char *resolve_entry = NULL;
    int force_ipv4 = 0;
    if (cloud_url_host(url, host, sizeof(host)) &&
        cloud_host_is_googleapis(host) &&
        cloud_googleapis_entry(host, entry, sizeof(entry))) {
        resolve_entry = entry;
        force_ipv4 = 1;
    }
    cloud_capture_t capture = { resp, resp_cap, 0, 0 };
    const char *ca;
    int embedded;
    char note[320] = "";
    cloud_try_t t = cloud_try_ca_req(url, force_ipv4, resolve_entry, 0,
                                     resp ? &capture : NULL,
                                     "PUT", NULL, (size_t)file_len,
                                     content_type, bearer, timeout_secs,
                                     file, &ca, &embedded, note,
                                     sizeof(note));
    (void)ca; (void)embedded; (void)note;
    if (http_out) *http_out = t.http;
    return t.res;
}

static CURLcode cloud_http_ex_file_progress(
                                   const char *url, FILE *file,
                                   unsigned long long file_len,
                                   const char *content_type,
                                   const char *bearer,
                                   char *resp, size_t resp_cap,
                                   long *http_out, long timeout_secs,
                                   cloud_progress_cb progress) {
    g_cloud_upload_progress = progress;
    CURLcode r = cloud_http_ex_file(url, file, file_len, content_type,
                                    bearer, resp, resp_cap, http_out,
                                    timeout_secs);
    g_cloud_upload_progress = NULL;
    return r;
}
#endif

// ---- minimal JSON field extraction (OAuth replies) ----

// Finds "key" : and returns a pointer just past the colon.
static const char *cloud_json_value(const char *json, const char *key) {
    if (!json || !key) return NULL;
    char needle[128];
    snprintf(needle, sizeof(needle), "\"%s\"", key);
    const char *p = json;
    while ((p = strstr(p, needle)) != NULL) {
        const char *q = p + strlen(needle);
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        if (*q == ':') {
            q++;
            while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
            return q;
        }
        p += strlen(needle);
    }
    return NULL;
}

// String field with JSON escapes decoded (\" \\ \/ \b \f \n \r \t
// and \uXXXX as UTF-8, surrogate pairs combined). Returns 1 on success.
static int cloud_json_string(const char *json, const char *key,
                             char *out, size_t cap) {
    const char *p = cloud_json_value(json, key);
    if (!p || *p != '"' || !out || cap == 0) return 0;
    p++;
    size_t o = 0;
    while (*p && *p != '"') {
        unsigned int cp;
        if (*p == '\\' && p[1]) {
            p++;
            switch (*p) {
            case 'n': cp = '\n'; p++; break;
            case 'r': cp = '\r'; p++; break;
            case 't': cp = '\t'; p++; break;
            case 'b': cp = '\b'; p++; break;
            case 'f': cp = '\f'; p++; break;
            case 'u': {
                if (!isxdigit((unsigned char)p[1]) || !isxdigit((unsigned char)p[2]) ||
                    !isxdigit((unsigned char)p[3]) || !isxdigit((unsigned char)p[4]))
                    return 0;
                char hex[5] = { p[1], p[2], p[3], p[4], 0 };
                cp = (unsigned int)strtol(hex, NULL, 16);
                p += 5;
                if (cp >= 0xD800 && cp <= 0xDBFF && p[0] == '\\' && p[1] == 'u' &&
                    isxdigit((unsigned char)p[2]) && isxdigit((unsigned char)p[3]) &&
                    isxdigit((unsigned char)p[4]) && isxdigit((unsigned char)p[5])) {
                    char hex2[5] = { p[2], p[3], p[4], p[5], 0 };
                    unsigned int lo = (unsigned int)strtol(hex2, NULL, 16);
                    if (lo >= 0xDC00 && lo <= 0xDFFF) {
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        p += 6;
                    }
                }
                break;
            }
            default: cp = (unsigned char)*p; p++; break;   // \" \\ \/
            }
        } else {
            cp = (unsigned char)*p++;
            // Raw UTF-8 bytes pass through one by one.
            if (o + 1 >= cap) return 0;
            out[o++] = (char)cp;
            continue;
        }
        char enc[4];
        int n;
        if (cp < 0x80) { enc[0] = (char)cp; n = 1; }
        else if (cp < 0x800) {
            enc[0] = (char)(0xC0 | (cp >> 6));
            enc[1] = (char)(0x80 | (cp & 0x3F)); n = 2;
        } else if (cp < 0x10000) {
            enc[0] = (char)(0xE0 | (cp >> 12));
            enc[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
            enc[2] = (char)(0x80 | (cp & 0x3F)); n = 3;
        } else {
            enc[0] = (char)(0xF0 | (cp >> 18));
            enc[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
            enc[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
            enc[3] = (char)(0x80 | (cp & 0x3F)); n = 4;
        }
        if (o + (size_t)n >= cap) return 0;
        memcpy(out + o, enc, n);
        o += n;
    }
    if (*p != '"') return 0;
    out[o] = '\0';
    return 1;
}

static int cloud_json_number(const char *json, const char *key, long *out) {
    const char *p = cloud_json_value(json, key);
    if (!p || !out) return 0;
    char *end = NULL;
    long v = strtol(p, &end, 10);
    if (end == p) return 0;
    *out = v;
    return 1;
}

// Short provider error detail for the panel status line and the sync
// log. Drive's classic shape is
//   {"error":{"errors":[{"reason":"accessNotConfigured",...}],
//             "message":"..."}}
// (newer Google errors may carry "status"/details[].reason instead),
// while Graph uses {"error":{"code":"accessDenied","message":"..."}}.
// Prefer the machine-readable reason/code; fall back to the message.
// The result is flattened to one line and truncated without splitting
// a UTF-8 sequence. Empty when the body has nothing usable.
static void cloud_error_detail(const char *json,
                               char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!json || !json[0]) return;
    static const char *const google_keys[] = {
        "reason", "status", "message", "error_description", "error"
    };
        const char *const *keys = google_keys;
    size_t key_count = sizeof(google_keys) / sizeof(google_keys[0]);
    char raw[2048] = "";
    for (size_t i = 0; i < key_count; i++) {
        raw[0] = '\0';
        if (cloud_json_string(json, keys[i], raw, sizeof(raw)) && raw[0])
            break;
        raw[0] = '\0';
    }
    if (!raw[0]) return;

    size_t o = 0;
    int pending_space = 0;
    for (const unsigned char *p = (const unsigned char *)raw; *p; p++) {
        unsigned char c = *p;
        if (c <= ' ' || c == 0x7f) {
            if (o) pending_space = 1;
            continue;
        }
        size_t char_len = 1;
        if (c >= 0xc2 && c <= 0xdf) char_len = 2;
        else if (c >= 0xe0 && c <= 0xef) char_len = 3;
        else if (c >= 0xf0 && c <= 0xf4) char_len = 4;
        else if (c >= 0x80) continue;   // stray continuation/invalid byte
        if (char_len > 1) {
            int valid = 1;
            for (size_t i = 1; i < char_len; i++)
                if ((p[i] & 0xc0) != 0x80) valid = 0;
            if (!valid) continue;
        }
        size_t need = char_len + (pending_space ? 1 : 0);
        if (o + need >= cap) break;
        if (pending_space) out[o++] = ' ';
        pending_space = 0;
        if (char_len == 1 && c == '(') out[o++] = '[';
        else if (char_len == 1 && c == ')') out[o++] = ']';
        else {
            memcpy(out + o, p, char_len);
            o += char_len;
        }
        p += char_len - 1;
    }
    out[o] = '\0';
}

// ---- form helpers ----

// Percent-encodes s into out (application/x-www-form-urlencoded).
static int cloud_form_escape(const char *s, char *out, size_t cap) {
    static const char hexd[] = "0123456789ABCDEF";
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (isalnum(*p) || *p == '-' || *p == '_' || *p == '.' || *p == '~') {
            if (o + 1 >= cap) return 0;
            out[o++] = (char)*p;
        } else {
            if (o + 3 >= cap) return 0;
            out[o++] = '%';
            out[o++] = hexd[*p >> 4];
            out[o++] = hexd[*p & 15];
        }
    }
    if (o >= cap) return 0;
    out[o] = '\0';
    return 1;
}

// Appends "&key=escaped(value)" (or "key=..." when body is empty).
static int cloud_form_add(char *body, size_t cap, const char *key,
                          const char *value) {
    size_t len = strlen(body);
    char esc[1024];
    if (!cloud_form_escape(value, esc, sizeof(esc))) return 0;
    int n = snprintf(body + len, cap - len, "%s%s=%s",
                     len ? "&" : "", key, esc);
    return n > 0 && (size_t)n < cap - len;
}
