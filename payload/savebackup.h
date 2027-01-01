// Autosync PS5 v1.6.1 — backup PORTATIL de saves de jogos.
//
// Separacao (regra do Fernando): saves e trofeus nunca se misturam.
//   - Drive:  PS5-Save-Backups   (trofeus: PS5-Trophy-Backups)
//   - Local:  /data/trophy_manager/save_backups/  (trofeus: backups/)
//   - Painel: aba Saves propria; status proprio; log proprio
//     (logs/saves.log); manifesto proprio (formato abaixo).
//
// Por que exportar descriptografado: a imagem selada do save so
// restaura no mesmo console/conta — nao sobrevive a formatacao nem
// a troca de console. O backup portatil monta a imagem (maquinaria
// herdada estilo garlic-savemgr em main.c: sceFsMountSaveData,
// authid 0x4800000000000010 no mount E no umount, staging em /data,
// PS4 sdimg_<nome> + <nome>.bin), copia os arquivos internos e o
// param.sfo para um zip com manifesto. A restauracao importa de
// volta: monta o slot existente, troca os arquivos internos,
// re-assina o param.sfo para a conta/perfil atuais quando difere
// (PS5: AID + UID; PS4: so AID — offsets do garlic: AID PS5 0x1B8,
// UID PS5 0x660, AID PS4 0x15C; aqui preferimos a entrada nomeada
// ACCOUNT_ID do SFO e os bytes-alvo lidos do save atual, sem
// depender de ordem de bytes nem do registro do sistema) e fecha
// com o authid certo, que e quando o sistema re-sela a imagem.
//
// Formato do zip (v1, compativel com backups antigos):
//   manifest.json
//   slots/<slot>/<arquivos internos...>
// manifest.json: {format:1, kind:"save-backup", portable:true,
//   title_id, game, uid, account_id (hex, do param.sfo), ps4,
//   created (unix), hash (fnv64 hex dos arquivos internos),
//   slots:[{name, image_size, savedata_directory, files:[
//     {path, size, fnv}]}]}
// v1.4.7: restaurar do zero nao funciona (provado no console) e
// abrir o jogo uma vez e requisito: "Para restaurar seu Save,
// abra o jogo ao menos uma vez." Sem slot existente a restauracao
// para com esse aviso, sem alterar nada. Criacao de slot, registro
// no savedata.db e gravacao/conferencia PS5PARAM foram removidos.
// O backup ainda le o param.sfo real do PS5PARAM (save_param_read_sfo)
// para o manifesto/re-assinatura; a restauracao em slot existente
// nao toca no PS5PARAM, que continua valido.
//
// v1.2.5-test: backup AUTOMATICO de saves na ativacao, como os
// trofeus: exporta/hash dos arquivos internos de cada jogo, so
// zipa e envia (PS5-Save-Backups) o que mudou desde a ultima
// rodada (cloud/save_auto_state.txt), nunca apaga nada, jogo em
// execucao e pulado. Roda depois do backup automatico de trofeus,
// com status/contagens proprios.
//
// Listar saves, backup manual/automatico (todos os slots) para
// o Drive, restaurar em slot existente (backup de seguranca previo;
// requisito: abrir o jogo uma vez e gerar um save antes). Nunca apaga o save original:
// qualquer falha de mount/umount aborta em PT e o original fica
// intocado (o write-back so acontece no umount bem-sucedido, via
// save_umount_internal). Jogo em execucao e recusado.
//
// Incluido de webpanel.h depois de cloudupload.h. A parte pura
// (SFO, zip em fluxo, manifesto, validacao) compila no host com
// -DSAVE_HOST_TEST para simulacao.

#ifndef SAVE_BACKUP_H
#define SAVE_BACKUP_H

#ifdef SAVE_HOST_TEST
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ctype.h>
#include <limits.h>
#include <sys/stat.h>
#include <dirent.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
#endif

#ifndef TM_ROOT
#define TM_ROOT "/data/trophy_manager"
#endif
#define SV_DIR        TM_ROOT "/save_backups"
#define SV_WORK       TM_ROOT "/save_backups/.work"
#define SV_LOG        TM_ROOT "/logs/saves.log"
#define SV_DRIVE_FOLDER "PS5-Save-Backups"
#define SV_FORMAT     1

// ---------- parte pura (host-testavel) ----------

static uint64_t sv_fnv64_update(uint64_t h, const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len; i++) { h ^= data[i]; h *= 1099511628211ULL; }
    return h;
}
#define SV_FNV_INIT 1469598103934665603ULL

static int sv_uid_ok(const char *s) {
    if (!s || strlen(s) != 8) return 0;
    for (int i = 0; i < 8; i++) if (!isxdigit((unsigned char)s[i])) return 0;
    return 1;
}

// PPSA12345 / CUSA12345
static int sv_title_ok(const char *s) {
    if (!s || strlen(s) != 9) return 0;
    for (int i = 0; i < 4; i++) if (s[i] < 'A' || s[i] > 'Z') return 0;
    for (int i = 4; i < 9; i++) if (!isdigit((unsigned char)s[i])) return 0;
    return 1;
}

// Nome de slot / arquivo de backup: sem caminho, sem "..".
static int sv_name_ok(const char *s) {
    if (!s || !s[0] || strlen(s) > 120) return 0;
    if (s[0] == '.') return 0;
    for (const char *p = s; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (!isalnum(c) && c != '.' && c != '-' && c != '_') return 0;
        if (c == '.' && p[1] == '.') return 0;
    }
    return 1;
}

// Snapshot do sistema (sdimg_sce_bu_*): copia de seguranca interna
// do PS5, nao e save de verdade. Fora de listagem, contagem,
// tamanho, backup e restauracao.
static int sv_is_snapshot(const char *name) {
    if (!name) return 0;
    if (!strncmp(name, "sdimg_", 6)) name += 6;
    return !strcmp(name, "sce_bu") || !strncmp(name, "sce_bu_", 7);
}


// Nome de zip de backup (novo ou antigo): sem caminho, sem controle.
// Espacos, acentos e apostrofo do nome do jogo sao bem-vindos.
static int sv_zip_name_ok(const char *s) {
    if (!s || !s[0] || strlen(s) > 240) return 0;
    if (s[0] == '.' || strstr(s, "..")) return 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++)
        if (*p < 0x20 || *p == 0x7f || *p == '/' || *p == '\\') return 0;
    size_t l = strlen(s);
    return l > 4 && !strcmp(s + l - 4, ".zip");
}

// Backup de seguranca pre-restauracao: nunca apagado na limpeza de
// anteriores; exclusao manual pede confirmacao nomeando o arquivo.
// Novo: "... - save - segurança.zip"; antigo: "..._seguranca.zip".
static int sv_backup_is_safety(const char *name) {
    if (!name) return 0;
    int is_save = 0, safety = 0;
    if (backup_parse_new_name(name, NULL, 0, &is_save, &safety))
        return is_save && safety;
    return strstr(name, "_seguranca.zip") != NULL;
}

// Nome antigo deste jogo/perfil: <TITLE>_<uid>_<data>[_seguranca].zip
static int sv_backup_legacy_matches(const char *name, const char *title_id,
                                    const char *uid) {
    if (!name || !title_id || !uid) return 0;
    char prefix[32];
    snprintf(prefix, sizeof(prefix), "%s_%s_", title_id, uid);
    size_t l = strlen(name);
    return !strncmp(name, prefix, strlen(prefix)) && l > 4 &&
           !strcmp(name + l - 4, ".zip");
}

// Nome (novo ou antigo) deste jogo, sem conferir perfil: no formato
// novo o perfil vem do manifesto do zip (sv_backup_local_matches).
static int sv_backup_matches(const char *name, const char *title_id,
                             const char *uid) {
    if (sv_backup_legacy_matches(name, title_id, uid)) return 1;
    char code[16];
    int is_save = 0;
    return backup_parse_new_name(name, code, sizeof(code), &is_save,
                                 NULL) && is_save &&
           title_id && !strcmp(code, title_id);
}
static int sv_backup_local_matches(const char *name, const char *title_id,
                                   const char *uid);

// Nome na nuvem correspondente ao zip local: o proprio nome ou o
// irmao _console/_consoleN criado quando ja havia um igual.
static int sv_remote_variant_of(const char *remote, const char *local) {
    if (!remote || !local) return 0;
    if (!strcmp(remote, local)) return 1;
    size_t ll = strlen(local);
    if (ll <= 4 || strcmp(local + ll - 4, ".zip")) return 0;
    char base[256];
    if (ll - 4 >= sizeof(base)) return 0;
    memcpy(base, local, ll - 4);
    base[ll - 4] = '\0';
    size_t bl = strlen(base);
    if (strncmp(remote, base, bl)) return 0;
    const char *rest = remote + bl;
    if (!strncmp(rest, " - ", 3) && isdigit((unsigned char)rest[3])) {
        const char *n = rest + 3;
        while (isdigit((unsigned char)*n)) n++;
        if (!strcmp(n, ".zip")) return 1;
    }
    if (!strcmp(rest, "_console.zip")) return 1;
    if (strncmp(rest, "_console", 8)) return 0;
    rest += 8;
    if (!isdigit((unsigned char)*rest)) return 0;
    while (isdigit((unsigned char)*rest)) rest++;
    return !strcmp(rest, ".zip");
}

// Caminho relativo seguro dentro do zip/mount: sem absoluto, sem
// "..", sem barra invertida, sem componente vazio.
static int sv_path_safe(const char *s) {
    if (!s || !s[0] || s[0] == '/' || strlen(s) > 512) return 0;
    const char *p = s;
    while (*p) {
        const char *slash = strchr(p, '/');
        size_t n = slash ? (size_t)(slash - p) : strlen(p);
        if (n == 0) return 0;
        if (n == 1 && p[0] == '.') return 0;
        if (n == 2 && p[0] == '.' && p[1] == '.') return 0;
        for (size_t i = 0; i < n; i++)
            if (p[i] == '\\' || p[i] == ':' || (unsigned char)p[i] < 0x20)
                return 0;
        if (!slash) break;
        p = slash + 1;
        if (!*p) return 0;   // barra no fim = diretorio, nao arquivo
    }
    return 1;
}

// ---------- param.sfo ----------
// PSF: magic \0PSF, versao, key_table, data_table, count (LE u32);
// entradas de 16 bytes: key_off u16, type u16, size u32, max u32,
// data_off u32.
static int sv_sfo_find(const uint8_t *buf, size_t len, const char *key,
                       size_t *off_out, uint32_t *size_out) {
    if (!buf || len < 20 || memcmp(buf, "\0PSF", 4)) return 0;
    uint32_t keys, data, count;
    memcpy(&keys, buf + 8, 4);
    memcpy(&data, buf + 12, 4);
    memcpy(&count, buf + 16, 4);
    size_t klen = strlen(key);
    for (uint32_t i = 0; i < count; i++) {
        size_t e = 20 + (size_t)i * 16;
        if (e + 16 > len) return 0;
        uint16_t koff; uint32_t size, doff;
        memcpy(&koff, buf + e, 2);
        memcpy(&size, buf + e + 4, 4);
        memcpy(&doff, buf + e + 12, 4);
        size_t kp = (size_t)keys + koff;
        if (kp + klen + 1 > len) continue;
        if (memcmp(buf + kp, key, klen) || buf[kp + klen]) continue;
        size_t vp = (size_t)data + doff;
        if (vp + size > len) return 0;
        if (off_out) *off_out = vp;
        if (size_out) *size_out = size;
        return 1;
    }
    return 0;
}

static int sv_sfo_string(const uint8_t *buf, size_t len, const char *key,
                         char *out, size_t cap) {
    size_t off; uint32_t size;
    if (!sv_sfo_find(buf, len, key, &off, &size)) return 0;
    size_t n = size;
    while (n && buf[off + n - 1] == '\0') n--;
    if (n >= cap) n = cap - 1;
    memcpy(out, buf + off, n);
    out[n] = '\0';
    return 1;
}

static int sv_sfo_int(const uint8_t *buf, size_t len, const char *key,
                      unsigned long long *out) {
    size_t off; uint32_t size;
    if (!sv_sfo_find(buf, len, key, &off, &size) || size < 4) return 0;
    uint32_t v32; memcpy(&v32, buf + off, 4);
    *out = v32;
    if (size >= 8) { uint64_t v64; memcpy(&v64, buf + off, 8); *out = v64; }
    return 1;
}

// Le o AID (8 bytes crus) do param.sfo: entrada ACCOUNT_ID, com
// fallback nos offsets fixos conhecidos (garlic). 1 = leu.
static int sv_sfo_read_aid(const uint8_t *buf, size_t len, int ps4,
                           uint8_t aid[8]) {
    size_t off; uint32_t size;
    if (sv_sfo_find(buf, len, "ACCOUNT_ID", &off, &size) && size >= 8) {
        memcpy(aid, buf + off, 8);
        return 1;
    }
    size_t fixed = ps4 ? 0x15C : 0x1B8;
    if (len >= fixed + 8) { memcpy(aid, buf + fixed, 8); return 1; }
    return 0;
}

// Re-assina: escreve o AID alvo (bytes crus lidos do save atual do
// perfil) e, no PS5, o UID alvo (4 bytes crus do param.sfo atual,
// offset 0x660 do garlic). Retorna bitmask: 1=AID, 2=UID escritos.
static int sv_sfo_resign(uint8_t *buf, size_t len, int ps4,
                         const uint8_t target_aid[8],
                         const uint8_t *target_uid4) {
    int done = 0;
    size_t off; uint32_t size;
    if (sv_sfo_find(buf, len, "ACCOUNT_ID", &off, &size) && size >= 8) {
        memcpy(buf + off, target_aid, 8);
        done |= 1;
    } else {
        size_t fixed = ps4 ? 0x15C : 0x1B8;
        if (len >= fixed + 8) { memcpy(buf + fixed, target_aid, 8); done |= 1; }
    }
    if (!ps4 && target_uid4 && len >= 0x660 + 4) {
        memcpy(buf + 0x660, target_uid4, 4);
        done |= 2;
    }
    return done;
}

// SFO real (do PS5PARAM) x placeholder zerado do PFS: real tem o
// magic PSF e conteudo; o placeholder e todo zero (sem magic).
static int sv_sfo_is_real(const uint8_t *buf, size_t len) {
    if (!buf || len < 20 || memcmp(buf, "\0PSF", 4)) return 0;
    for (size_t i = 4; i < len; i++) if (buf[i]) return 1;
    return 0;
}

// ---------- zip em fluxo (stored, ZIP64 quando precisa) ----------

static uint32_t sv_crc32_update(uint32_t crc, const uint8_t *data, size_t len) {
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
    crc ^= 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++)
        crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

typedef struct {
    char arc[560];          // nome dentro do zip
    char disk[PATH_MAX];    // arquivo no disco ("" = usar mem)
    const uint8_t *mem;     // conteudo em memoria (manifesto)
    size_t mem_len;
    unsigned long long size;
    uint32_t crc;
    unsigned long long offset;
    int zip64;
} sv_zip_entry_t;

static int sv_wr(FILE *f, const void *data, size_t len) {
    return len == 0 || fwrite(data, 1, len, f) == len;
}
static int sv_wr16(FILE *f, uint16_t v) {
    uint8_t b[2] = { (uint8_t)v, (uint8_t)(v >> 8) };
    return sv_wr(f, b, 2);
}
static int sv_wr32(FILE *f, uint32_t v) {
    uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8),
                     (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
    return sv_wr(f, b, 4);
}
static int sv_wr64(FILE *f, unsigned long long v) {
    uint8_t b[8];
    for (int i = 0; i < 8; i++) b[i] = (uint8_t)(v >> (8 * i));
    return sv_wr(f, b, 8);
}

// CRC + tamanho de um arquivo, em fluxo.
static int sv_file_crc_size(const char *path, uint32_t *crc,
                            unsigned long long *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    uint8_t buf[65536];
    uint32_t c = 0;
    unsigned long long total = 0;
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        c = sv_crc32_update(c, buf, n);
        total += n;
    }
    int ok = feof(f) != 0;
    fclose(f);
    if (!ok) return 0;
    *crc = c;
    *size = total;
    return 1;
}

// Escreve o zip inteiro em fluxo: nenhuma entrada vai para a memoria
// (exceto o manifesto, pequeno). progress(done,total) opcional.
static int sv_zip_write(FILE *out, sv_zip_entry_t *entries, int count,
                        void (*progress)(unsigned long long,
                                         unsigned long long)) {
    const uint16_t dos_time = 0;
    const uint16_t dos_date = (uint16_t)(((2020 - 1980) << 9) | (1 << 5) | 1);
    unsigned long long total_bytes = 0, done_bytes = 0;
    for (int i = 0; i < count; i++) {
        sv_zip_entry_t *e = &entries[i];
        if (e->mem) {
            e->size = e->mem_len;
            e->crc = sv_crc32_update(0, e->mem, e->mem_len);
        } else if (!sv_file_crc_size(e->disk, &e->crc, &e->size)) {
            return 0;
        }
        total_bytes += e->size;
    }
    for (int i = 0; i < count; i++) {
        sv_zip_entry_t *e = &entries[i];
        long pos = ftell(out);
        if (pos < 0) return 0;
        e->offset = (unsigned long long)pos;
        e->zip64 = e->size >= 0xFFFFFFFFULL || e->offset >= 0xFFFFFFFFULL;
        uint32_t sz32 = e->zip64 ? 0xFFFFFFFFu : (uint32_t)e->size;
        if (!sv_wr32(out, 0x04034b50u) ||
            !sv_wr16(out, e->zip64 ? 45 : 20) ||
            !sv_wr16(out, 0x0800) ||           // nomes UTF-8
            !sv_wr16(out, 0) ||                // stored
            !sv_wr16(out, dos_time) || !sv_wr16(out, dos_date) ||
            !sv_wr32(out, e->crc) || !sv_wr32(out, sz32) ||
            !sv_wr32(out, sz32) ||
            !sv_wr16(out, (uint16_t)strlen(e->arc)) ||
            !sv_wr16(out, e->zip64 ? 20 : 0) ||
            !sv_wr(out, e->arc, strlen(e->arc)))
            return 0;
        if (e->zip64) {
            if (!sv_wr16(out, 0x0001) || !sv_wr16(out, 16) ||
                !sv_wr64(out, e->size) || !sv_wr64(out, e->size))
                return 0;
        }
        if (e->mem) {
            if (!sv_wr(out, e->mem, e->mem_len)) return 0;
            done_bytes += e->size;
        } else {
            FILE *in = fopen(e->disk, "rb");
            if (!in) return 0;
            uint8_t buf[65536];
            size_t n;
            int ok = 1;
            while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
                if (!sv_wr(out, buf, n)) { ok = 0; break; }
                done_bytes += n;
                if (progress) progress(done_bytes, total_bytes);
            }
            if (ferror(in)) ok = 0;
            fclose(in);
            if (!ok) return 0;
        }
        if (progress) progress(done_bytes, total_bytes);
    }
    long central_pos = ftell(out);
    if (central_pos < 0) return 0;
    int need64 = (unsigned long long)central_pos >= 0xFFFFFFFFULL ||
                 count >= 0xFFFF;
    for (int i = 0; i < count; i++) {
        sv_zip_entry_t *e = &entries[i];
        int z64 = e->zip64 || e->offset >= 0xFFFFFFFFULL;
        if (z64) need64 = 1;
        uint32_t sz32 = e->size >= 0xFFFFFFFFULL ? 0xFFFFFFFFu
                                                 : (uint32_t)e->size;
        uint32_t off32 = e->offset >= 0xFFFFFFFFULL ? 0xFFFFFFFFu
                                                    : (uint32_t)e->offset;
        // extra zip64: so os campos que estouraram, na ordem do padrao
        uint16_t extra = 0;
        if (sz32 == 0xFFFFFFFFu) extra = (uint16_t)(extra + 16);
        if (off32 == 0xFFFFFFFFu) extra = (uint16_t)(extra + 8);
        if (!sv_wr32(out, 0x02014b50u) ||
            !sv_wr16(out, z64 ? 45 : 20) || !sv_wr16(out, z64 ? 45 : 20) ||
            !sv_wr16(out, 0x0800) || !sv_wr16(out, 0) ||
            !sv_wr16(out, dos_time) || !sv_wr16(out, dos_date) ||
            !sv_wr32(out, e->crc) || !sv_wr32(out, sz32) ||
            !sv_wr32(out, sz32) ||
            !sv_wr16(out, (uint16_t)strlen(e->arc)) ||
            !sv_wr16(out, extra ? (uint16_t)(extra + 4) : 0) ||
            !sv_wr16(out, 0) || !sv_wr16(out, 0) || !sv_wr16(out, 0) ||
            !sv_wr32(out, 0) || !sv_wr32(out, off32) ||
            !sv_wr(out, e->arc, strlen(e->arc)))
            return 0;
        if (extra) {
            if (!sv_wr16(out, 0x0001) || !sv_wr16(out, extra)) return 0;
            if (sz32 == 0xFFFFFFFFu &&
                (!sv_wr64(out, e->size) || !sv_wr64(out, e->size)))
                return 0;
            if (off32 == 0xFFFFFFFFu && !sv_wr64(out, e->offset))
                return 0;
        }
    }
    long end_pos = ftell(out);
    if (end_pos < 0) return 0;
    unsigned long long central_size =
        (unsigned long long)(end_pos - central_pos);
    if (central_size >= 0xFFFFFFFFULL) need64 = 1;
    if (need64) {
        unsigned long long eocd64 = (unsigned long long)end_pos;
        if (!sv_wr32(out, 0x06064b50u) || !sv_wr64(out, 44) ||
            !sv_wr16(out, 45) || !sv_wr16(out, 45) ||
            !sv_wr32(out, 0) || !sv_wr32(out, 0) ||
            !sv_wr64(out, (unsigned long long)count) ||
            !sv_wr64(out, (unsigned long long)count) ||
            !sv_wr64(out, central_size) ||
            !sv_wr64(out, (unsigned long long)central_pos) ||
            !sv_wr32(out, 0x07064b50u) || !sv_wr32(out, 0) ||
            !sv_wr64(out, eocd64) || !sv_wr32(out, 1))
            return 0;
    }
    uint16_t cnt16 = count >= 0xFFFF ? 0xFFFF : (uint16_t)count;
    uint32_t csz32 = central_size >= 0xFFFFFFFFULL
                         ? 0xFFFFFFFFu : (uint32_t)central_size;
    uint32_t coff32 = (unsigned long long)central_pos >= 0xFFFFFFFFULL
                          ? 0xFFFFFFFFu : (uint32_t)central_pos;
    if (!sv_wr32(out, 0x06054b50u) || !sv_wr16(out, 0) ||
        !sv_wr16(out, 0) || !sv_wr16(out, cnt16) || !sv_wr16(out, cnt16) ||
        !sv_wr32(out, csz32) || !sv_wr32(out, coff32) || !sv_wr16(out, 0))
        return 0;
    return fflush(out) == 0;
}

// ---------- leitura/extracao de zip (stored) ----------

typedef struct {
    char arc[560];
    unsigned long long size, offset;   // offset dos dados
    uint32_t crc;
} sv_zip_item_t;

static uint16_t sv_rd16(const uint8_t *p) {
    return (uint16_t)(p[0] | (p[1] << 8));
}
static uint32_t sv_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static unsigned long long sv_rd64(const uint8_t *p) {
    unsigned long long v = 0;
    for (int i = 7; i >= 0; i--) v = (v << 8) | p[i];
    return v;
}

// Lista as entradas (stored) do zip. Caller libera *out.
static int sv_zip_list(const char *path, sv_zip_item_t **out) {
    *out = NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long fsize = ftell(f);
    if (fsize < 22) { fclose(f); return -1; }
    long tail = fsize > 66000 ? 66000 : fsize;
    uint8_t *buf = malloc((size_t)tail);
    if (!buf) { fclose(f); return -1; }
    fseek(f, fsize - tail, SEEK_SET);
    if (fread(buf, 1, (size_t)tail, f) != (size_t)tail) {
        free(buf); fclose(f); return -1;
    }
    long eocd = -1;
    for (long i = tail - 22; i >= 0; i--)
        if (sv_rd32(buf + i) == 0x06054b50u) { eocd = i; break; }
    if (eocd < 0) { free(buf); fclose(f); return -1; }
    unsigned long long count = sv_rd16(buf + eocd + 10);
    unsigned long long central = sv_rd32(buf + eocd + 16);
    // ZIP64: locator logo antes do EOCD classico
    if ((count == 0xFFFF || central == 0xFFFFFFFFULL) && eocd >= 20 &&
        sv_rd32(buf + eocd - 20) == 0x07064b50u) {
        unsigned long long eocd64 = sv_rd64(buf + eocd - 20 + 8);
        uint8_t rec[56];
        if (fseek(f, (long)eocd64, SEEK_SET) != 0 ||
            fread(rec, 1, sizeof(rec), f) != sizeof(rec) ||
            sv_rd32(rec) != 0x06064b50u) {
            free(buf); fclose(f); return -1;
        }
        count = sv_rd64(rec + 32);
        central = sv_rd64(rec + 48);
    }
    free(buf);
    if (count > 100000) { fclose(f); return -1; }
    sv_zip_item_t *items = calloc(count ? (size_t)count : 1, sizeof(*items));
    if (!items) { fclose(f); return -1; }
    if (fseek(f, (long)central, SEEK_SET) != 0) {
        free(items); fclose(f); return -1;
    }
    for (unsigned long long i = 0; i < count; i++) {
        uint8_t h[46];
        if (fread(h, 1, sizeof(h), f) != sizeof(h) ||
            sv_rd32(h) != 0x02014b50u) {
            free(items); fclose(f); return -1;
        }
        uint16_t method = sv_rd16(h + 10);
        uint16_t nlen = sv_rd16(h + 28);
        uint16_t elen = sv_rd16(h + 30);
        uint16_t clen = sv_rd16(h + 32);
        unsigned long long size = sv_rd32(h + 24);
        unsigned long long off = sv_rd32(h + 42);
        if (method != 0 || nlen == 0 || nlen >= sizeof(items[i].arc)) {
            free(items); fclose(f); return -1;
        }
        if (fread(items[i].arc, 1, nlen, f) != nlen) {
            free(items); fclose(f); return -1;
        }
        items[i].arc[nlen] = '\0';
        items[i].crc = sv_rd32(h + 16);
        if (elen) {
            uint8_t *extra = malloc(elen);
            if (!extra || fread(extra, 1, elen, f) != elen) {
                free(extra); free(items); fclose(f); return -1;
            }
            size_t p = 0;
            while (p + 4 <= elen) {
                uint16_t tag = sv_rd16(extra + p);
                uint16_t sz = sv_rd16(extra + p + 2);
                if (tag == 0x0001) {
                    size_t q = p + 4;
                    if (size == 0xFFFFFFFFULL && q + 8 <= p + 4 + sz) {
                        size = sv_rd64(extra + q); q += 8;
                        if (q + 8 <= p + 4 + sz) q += 8;   // compressed
                    }
                    if (off == 0xFFFFFFFFULL && q + 8 <= p + 4 + sz)
                        off = sv_rd64(extra + q);
                }
                p += 4 + sz;
            }
            free(extra);
        }
        if (clen && fseek(f, clen, SEEK_CUR) != 0) {
            free(items); fclose(f); return -1;
        }
        items[i].size = size;
        // offset dos dados: cabecalho local + nome + extra local
        long here = ftell(f);
        uint8_t lh[30];
        if (fseek(f, (long)off, SEEK_SET) != 0 ||
            fread(lh, 1, sizeof(lh), f) != sizeof(lh) ||
            sv_rd32(lh) != 0x04034b50u) {
            free(items); fclose(f); return -1;
        }
        items[i].offset = off + 30 + sv_rd16(lh + 26) + sv_rd16(lh + 28);
        if (fseek(f, here, SEEK_SET) != 0) {
            free(items); fclose(f); return -1;
        }
    }
    fclose(f);
    *out = items;
    return (int)count;
}

// Extrai uma entrada para um arquivo, conferindo CRC. Em fluxo.
static int sv_zip_extract_one(const char *zip_path,
                              const sv_zip_item_t *item,
                              const char *dst) {
    FILE *in = fopen(zip_path, "rb");
    if (!in) return 0;
    FILE *out = fopen(dst, "wb");
    if (!out) { fclose(in); return 0; }
    int ok = fseek(in, (long)item->offset, SEEK_SET) == 0;
    unsigned long long left = item->size;
    uint32_t crc = 0;
    uint8_t buf[65536];
    while (ok && left) {
        size_t want = left > sizeof(buf) ? sizeof(buf) : (size_t)left;
        size_t n = fread(buf, 1, want, in);
        if (!n) { ok = 0; break; }
        crc = sv_crc32_update(crc, buf, n);
        if (fwrite(buf, 1, n, out) != n) { ok = 0; break; }
        left -= n;
    }
    if (fclose(out) != 0) ok = 0;
    fclose(in);
    if (ok && crc != item->crc) ok = 0;
    if (!ok) unlink(dst);
    return ok;
}

// Le uma entrada pequena para a memoria (manifesto). Caller libera.
static char *sv_zip_read_entry(const char *zip_path, const char *arc,
                               size_t cap) {
    sv_zip_item_t *items = NULL;
    int n = sv_zip_list(zip_path, &items);
    if (n < 0) return NULL;
    char *result = NULL;
    for (int i = 0; i < n; i++) {
        if (strcmp(items[i].arc, arc)) continue;
        if (items[i].size > cap) break;
        FILE *f = fopen(zip_path, "rb");
        if (!f) break;
        result = malloc((size_t)items[i].size + 1);
        if (result &&
            (fseek(f, (long)items[i].offset, SEEK_SET) != 0 ||
             fread(result, 1, (size_t)items[i].size, f) !=
                 (size_t)items[i].size)) {
            free(result);
            result = NULL;
        }
        if (result) result[items[i].size] = '\0';
        fclose(f);
        break;
    }
    free(items);
    return result;
}

// Metadados do manifesto de um zip local (titulo/perfil/jogo/hash).
// E assim que nome novo e antigo se associam ao jogo/perfil certos.
static int sv_manifest_field(const char *json, const char *key,
                             char *out, size_t cap) {
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\":\"", key);
    const char *at = strstr(json, pat);
    if (!at) return 0;
    at += strlen(pat);
    size_t o = 0;
    for (; *at && *at != '"' && o + 1 < cap; at++) {
        if (*at == '\\' && at[1]) at++;
        out[o++] = *at;
    }
    out[o] = '\0';
    return o > 0;
}
static int sv_backup_local_meta(const char *name, char *title_out,
                                size_t title_cap, char *uid_out,
                                size_t uid_cap, char *game_out,
                                size_t game_cap, char *hash_out,
                                size_t hash_cap) {
    if (title_out && title_cap) title_out[0] = '\0';
    if (uid_out && uid_cap) uid_out[0] = '\0';
    if (game_out && game_cap) game_out[0] = '\0';
    if (hash_out && hash_cap) hash_out[0] = '\0';
    if (!sv_zip_name_ok(name)) return 0;
    // Antigo: titulo/perfil estao no proprio nome.
    if (strlen(name) > 19 && name[9] == '_' && name[18] == '_') {
        char t[10], u[9];
        snprintf(t, sizeof(t), "%.9s", name);
        snprintf(u, sizeof(u), "%.8s", name + 10);
        if (sv_title_ok(t) && sv_uid_ok(u)) {
            if (title_out) snprintf(title_out, title_cap, "%s", t);
            if (uid_out) snprintf(uid_out, uid_cap, "%s", u);
        }
    }
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", SV_DIR, name);
    char *manifest = sv_zip_read_entry(path, "manifest.json", 4 << 20);
    if (!manifest) return title_out && title_out[0] != '\0';
    char t[16] = "", u[16] = "";
    if (sv_manifest_field(manifest, "title_id", t, sizeof(t)) &&
        sv_title_ok(t) && title_out)
        snprintf(title_out, title_cap, "%s", t);
    if (sv_manifest_field(manifest, "uid", u, sizeof(u)) &&
        sv_uid_ok(u) && uid_out)
        snprintf(uid_out, uid_cap, "%s", u);
    if (game_out) sv_manifest_field(manifest, "game", game_out, game_cap);
    if (hash_out) sv_manifest_field(manifest, "hash", hash_out, hash_cap);
    free(manifest);
    return title_out && title_out[0] != '\0';
}
static int sv_backup_local_matches(const char *name, const char *title_id,
                                   const char *uid) {
    if (sv_backup_legacy_matches(name, title_id, uid)) return 1;
    if (!sv_backup_matches(name, title_id, uid)) return 0;
    char t[16] = "", u[16] = "";
    return sv_backup_local_meta(name, t, sizeof(t), u, sizeof(u),
                                NULL, 0, NULL, 0) &&
           !strcmp(t, title_id) && !strcmp(u, uid);
}

// mkdir -p para um diretorio (componentes ja validados).
static int sv_mkdirs(const char *dir) {
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s", dir);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0700);
            *p = '/';
        }
    }
    mkdir(tmp, 0700);
    struct stat st;
    return stat(tmp, &st) == 0 && S_ISDIR(st.st_mode);
}

static int sv_mkparent(const char *path) {
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s", path);
    char *s = strrchr(tmp, '/');
    if (!s) return 1;
    *s = '\0';
    return sv_mkdirs(tmp);
}

// Remove recursivamente (so dentro das nossas pastas de trabalho).
static void sv_rmtree(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return;
    if (!S_ISDIR(st.st_mode)) { unlink(path); return; }
    DIR *d = opendir(path);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char p[PATH_MAX];
        snprintf(p, sizeof(p), "%s/%s", path, e->d_name);
        sv_rmtree(p);
    }
    if (d) closedir(d);
    rmdir(path);
}

#ifndef SAVE_HOST_TEST
// ================= console =================
// Depende de: save_mount_internal/save_umount_internal/g_save_mtx/
// g_save_err (main.c), find_running_game_app (main.c), g_busy
// (main.c), cloud_* (cloud.h/cloudlogin.h/cloudupload.h),
// tm_account (webpanel.h, so como fallback de exibicao).

static pthread_mutex_t g_sv_mtx = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_sv_running = 0;
static volatile long g_sv_since = 0;        // inicio da operacao atual
static char g_sv_line[640] =
    "Saves: nenhum backup de save nesta sess\xc3\xa3o ainda.";
static void sv_log(const char *fmt, ...);
// Avisos que a linha final nao pode esconder (v1.2.2-test): backup
// sem metadados reais e restauracao criando slot de backup antigo.
static int g_sv_last_param_warn = 0;

// g_sv_mtx so protege a copia da linha (microssegundos): o status
// NUNCA espera o worker, nem com mount/upload longos em andamento.
static void sv_set_line(const char *s) {
    pthread_mutex_lock(&g_sv_mtx);
    snprintf(g_sv_line, sizeof(g_sv_line), "%s", s);
    pthread_mutex_unlock(&g_sv_mtx);
}
// Fase nova: atualiza a linha do painel e registra com horario no log.
static void sv_phase(const char *fmt, ...) {
    char line[640];
    va_list ap; va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    sv_set_line(line);
    sv_log("%s", line);
}
static void sv_line(char *out, size_t cap) {
    pthread_mutex_lock(&g_sv_mtx);
    snprintf(out, cap, "%s", g_sv_line);
    pthread_mutex_unlock(&g_sv_mtx);
    // Heartbeat: mesmo com o worker preso numa chamada longa (mount
    // de ate 45 s, upload), o tempo decorrido muda a cada leitura.
    if (g_sv_running && g_sv_since) {
        long el = (long)time(NULL) - g_sv_since;
        if (el >= 2) {
            size_t l = strlen(out);
            if (l + 24 < cap)
                snprintf(out + l, cap - l, " (h\xc3\xa1 %ld s)", el);
        }
    }
}
static int sv_running(void) { return g_sv_running; }

// Status leve para o poll do painel: sem enumerar jogos/backups.
static size_t sv_status_json(uint8_t *b, size_t cap) {
    char line[700], eline[1100];
    sv_line(line, sizeof(line));
    cloud_json_escape_into(eline, sizeof(eline), line);
    long el = (g_sv_running && g_sv_since)
                  ? (long)time(NULL) - g_sv_since : 0;
    return (size_t)snprintf((char *)b, cap,
        "{\"line\":\"%s\",\"running\":%s,\"elapsed\":%ld,"
        "\"epoch\":%ld,\"tz_offset\":%ld}",
        eline, sv_running() ? "true" : "false", el,
        (long)time(NULL), cloud_tz_offset());
}

static void sv_log(const char *fmt, ...) {
    mkdir(TM_ROOT, 0755);
    mkdir(TM_ROOT "/logs", 0755);
    FILE *f = fopen(SV_LOG, "a");
    if (!f) return;
    time_t now = time(NULL); char when[32]; struct tm tmv;
    gmtime_r(&now, &tmv); strftime(when, sizeof(when), "%F %T", &tmv);
    fprintf(f, "%s UTC ", when);
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f);
    fclose(f);
}

// Nome do jogo: PS5 guarda em param.json (localizedParameters/
// titleName), PS4 em param.sfo (TITLE); fallback o banco de trofeus
// (mesma fonte da lista de trofeus) e por fim o title id. Cache
// simples: a lista do painel recarrega a cada poucos segundos.
static int sv_name_from_param_json(const char *path, char *out, size_t cap) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    static char buf[65536];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    // Idioma do console primeiro, depois en, depois pt-BR,
    // depois o idioma padrao do jogo, depois o primeiro nome.
    const char *order[8];
    char console_key[24], base_key[24];
    snprintf(console_key, sizeof(console_key), "\"%s\"", effective_lang_tag());
    char base[8]; snprintf(base, sizeof(base), "%.2s", effective_lang_tag());
    // variantes comuns da mesma lingua (es-ES/es-419, pt-BR/pt-PT...)
    const char *variant = !strcmp(base, "es") ? "\"es-419\"" :
                          !strcmp(base, "pt") ? "\"pt-PT\"" :
                          !strcmp(base, "en") ? "\"en-GB\"" :
                          !strcmp(base, "fr") ? "\"fr-CA\"" :
                          !strcmp(base, "ar") ? "\"ar\"" : NULL;
    snprintf(base_key, sizeof(base_key), "\"%s\"", base);
    int oi = 0;
    order[oi++] = console_key;
    if (variant) order[oi++] = variant;
    order[oi++] = "\"en-US\"";
    order[oi++] = "\"en-GB\"";
    order[oi++] = "\"pt-BR\"";
    order[oi++] = NULL;
    for (int i = 0; order[i]; i++) {
        const char *at = strstr(buf, order[i]);
        if (at && cloud_json_string(at, "titleName", out, cap) && out[0])
            return 1;
    }
    (void)base_key;
    char deflang[32];
    if (cloud_json_string(buf, "defaultLanguage", deflang,
                          sizeof(deflang)) && deflang[0]) {
        char key[40];
        snprintf(key, sizeof(key), "\"%s\"", deflang);
        const char *at = strstr(buf, key);
        if (at && cloud_json_string(at, "titleName", out, cap) && out[0])
            return 1;
    }
    return cloud_json_string(buf, "titleName", out, cap) && out[0];
}
static int sv_name_from_sfo(const char *path, char *out, size_t cap) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    uint8_t buf[16384];
    size_t n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    char title[256];
    if (sv_sfo_string(buf, n, "TITLE", title, sizeof(title)) && title[0]) {
        snprintf(out, cap, "%s", title);
        return 1;
    }
    return 0;
}
static int sv_name_from_trophy_db(const char *title_id, char *out,
                                  size_t cap) {
    DIR *home = opendir("/user/home");
    struct dirent *e;
    int found = 0;
    while (home && !found && (e = readdir(home))) {
        if (!sv_uid_ok(e->d_name) || tm_db_busy(e->d_name)) continue;
        char db[PATH_MAX];
        snprintf(db, sizeof(db), "/user/home/%s/" TM_DB, e->d_name);
        sqlite3 *h = NULL; sqlite3_stmt *q = NULL;
        if (sqlite3_open_v2(db, &h, SQLITE_OPEN_READONLY, 0) == SQLITE_OK &&
            sqlite3_prepare_v2(h,
                "SELECT t.name FROM titles t JOIN id_bindings x "
                "ON x.titleid=t.titleid WHERE x.nptitleid=? LIMIT 1",
                -1, &q, 0) == SQLITE_OK) {
            sqlite3_bind_text(q, 1, title_id, -1, SQLITE_TRANSIENT);
            if (sqlite3_step(q) == SQLITE_ROW) {
                const char *name = (const char *)sqlite3_column_text(q, 0);
                if (name && name[0] && strcmp(name, title_id)) {
                    snprintf(out, cap, "%s", name);
                    found = 1;
                }
            }
        }
        sqlite3_finalize(q);
        sqlite3_close(h);
    }
    if (home) closedir(home);
    return found;
}
static pthread_mutex_t g_sv_name_mtx = PTHREAD_MUTEX_INITIALIZER;
static void sv_game_name_locked(const char *title_id, char *out, size_t cap);
static void sv_game_name(const char *title_id, char *out, size_t cap) {
    pthread_mutex_lock(&g_sv_name_mtx);
    sv_game_name_locked(title_id, out, cap);
    pthread_mutex_unlock(&g_sv_name_mtx);
}
static void sv_game_name_locked(const char *title_id, char *out, size_t cap) {
    snprintf(out, cap, "%s", title_id);
    static struct { char id[10]; char name[256]; } cache[160];
    static int cache_n = 0;
    for (int i = 0; i < cache_n; i++)
        if (!strcmp(cache[i].id, title_id)) {
            snprintf(out, cap, "%s", cache[i].name);
            return;
        }
    char path[PATH_MAX], name[256] = "";
    static const char *const json_paths[] = {
        "/system_data/priv/appmeta/%s/param.json",
        "/user/app/%s/sce_sys/param.json",
        "/mnt/ext0/user/app/%s/sce_sys/param.json",
        "/mnt/ext1/user/app/%s/sce_sys/param.json",
    };
    for (size_t i = 0; i < sizeof(json_paths) / sizeof(*json_paths) && !name[0]; i++) {
        snprintf(path, sizeof(path), json_paths[i], title_id);
        sv_name_from_param_json(path, name, sizeof(name));
    }
    static const char *const sfo_paths[] = {
        "/system_data/priv/appmeta/%s/param.sfo",
        "/user/app/%s/sce_sys/param.sfo",
        "/mnt/ext0/user/app/%s/sce_sys/param.sfo",
        "/mnt/ext1/user/app/%s/sce_sys/param.sfo",
    };
    for (size_t i = 0; i < sizeof(sfo_paths) / sizeof(*sfo_paths) && !name[0]; i++) {
        snprintf(path, sizeof(path), sfo_paths[i], title_id);
        sv_name_from_sfo(path, name, sizeof(name));
    }
    if (!name[0]) sv_name_from_trophy_db(title_id, name, sizeof(name));
    if (!name[0] || !strcmp(name, title_id)) return;
    snprintf(out, cap, "%s", name);
    if (cache_n < 160) {
        snprintf(cache[cache_n].id, sizeof(cache[cache_n].id), "%s", title_id);
        snprintf(cache[cache_n].name, sizeof(cache[cache_n].name), "%s", name);
        cache_n++;
    }
}

static void sv_username(const char *uid, char *out, size_t cap) {
    snprintf(out, cap, "#%s", uid);
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "/user/home/%s/username.dat", uid);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char buf[128] = "";
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    // username.dat pode vir em UTF-16LE; reduz para ASCII legivel
    char clean[64];
    size_t o = 0;
    for (size_t i = 0; i < n && o + 1 < sizeof(clean); i++)
        if (buf[i] >= 0x20 && buf[i] < 0x7F) clean[o++] = buf[i];
    clean[o] = '\0';
    if (o >= 2) snprintf(out, cap, "%s", clean);
}

// Um slot de save no console.
typedef struct {
    char name[128];        // nome do slot (sem sdimg_ no PS4)
    char image[PATH_MAX];  // caminho da imagem selada
    unsigned long long size;
    long mtime;
} sv_slot_t;

// Enumera os slots de um jogo/perfil. Caller libera.
static int sv_list_slots(const char *uid, const char *title_id, int ps4,
                         sv_slot_t **out) {
    *out = NULL;
    char dir[PATH_MAX];
    snprintf(dir, sizeof(dir), "/user/home/%s/%s/%s", uid,
             ps4 ? "savedata" : "savedata_prospero", title_id);
    DIR *d = opendir(dir);
    if (!d) return 0;
    int count = 0, cap = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        const char *name = e->d_name;
        if (ps4) {
            if (strncmp(name, "sdimg_", 6)) continue;   // .bin nao e slot
            name += 6;
        }
        if (!sv_name_ok(name)) continue;
        if (sv_is_snapshot(name)) continue;   // snapshot do sistema
        char p[PATH_MAX];
        snprintf(p, sizeof(p), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        if (count == cap) {
            int c = cap ? cap * 2 : 8;
            sv_slot_t *arr = realloc(*out, c * sizeof(*arr));
            if (!arr) break;
            *out = arr; cap = c;
        }
        sv_slot_t *s = &(*out)[count++];
        memset(s, 0, sizeof(*s));
        snprintf(s->name, sizeof(s->name), "%s", name);
        snprintf(s->image, sizeof(s->image), "%s", p);
        s->size = (unsigned long long)st.st_size;
        s->mtime = (long)st.st_mtime;
    }
    closedir(d);
    return count;
}

// Arquivo interno coletado de um slot montado.
typedef struct {
    char rel[512];
    char disk[PATH_MAX];   // copia na pasta de trabalho
    unsigned long long size;
    uint64_t fnv;
} sv_inner_t;

typedef struct {
    char name[128];
    unsigned long long image_size;
    char savedata_directory[128];
    sv_inner_t *files;
    int count, cap;
    uint8_t aid[8];
    int has_aid;
    uint8_t uid4[4];
    int has_uid4;
    // Metadados p/ registro no savedata.db (etapa 2)
    int param_real;        // param.sfo real (PS5PARAM), nao placeholder
    char main_title[128];
    char sub_title[128];
    char detail[256];
    unsigned long long list_param, blocks, system_blocks;
} sv_slot_export_t;

static void sv_export_free(sv_slot_export_t *slots, int count) {
    for (int i = 0; i < count; i++) free(slots[i].files);
    free(slots);
}

static unsigned long long g_sv_copied = 0;
static long g_sv_copy_tick = 0;
static void sv_copy_progress(unsigned long long add) {
    g_sv_copied += add;
    long now = (long)time(NULL);
    if (now == g_sv_copy_tick) return;
    g_sv_copy_tick = now;
    char line[640];
    // KB abaixo de 1 MB: save pequeno ficava "0 MB" parado (foto do
    // Fernando, 24 s sem sair do zero).
    if (g_sv_copied < 1024 * 1024)
        snprintf(line, sizeof(line),
                 "Saves: copiando os arquivos do save... %llu KB",
                 g_sv_copied / 1024);
    else
        snprintf(line, sizeof(line),
                 "Saves: copiando os arquivos do save... %.1f MB",
                 (double)g_sv_copied / (1024.0 * 1024.0));
    sv_set_line(line);
}

// Copia recursiva mount -> trabalho, com fnv por arquivo.
static int sv_collect_inner(const char *mount_root, const char *rel,
                            const char *work_root,
                            sv_slot_export_t *slot) {
    char dir[PATH_MAX];
    snprintf(dir, sizeof(dir), "%s%s%s", mount_root, rel[0] ? "/" : "", rel);
    DIR *d = opendir(dir);
    if (!d) return 0;
    int ok = 1;
    struct dirent *e;
    while (ok && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char child_rel[512], src[PATH_MAX];
        snprintf(child_rel, sizeof(child_rel), "%s%s%s",
                 rel, rel[0] ? "/" : "", e->d_name);
        if (!sv_path_safe(child_rel)) continue;
        snprintf(src, sizeof(src), "%s/%s", mount_root, child_rel);
        struct stat st;
        if (stat(src, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            ok = sv_collect_inner(mount_root, child_rel, work_root, slot);
            continue;
        }
        if (!S_ISREG(st.st_mode)) continue;
        if (slot->count == slot->cap) {
            int c = slot->cap ? slot->cap * 2 : 32;
            sv_inner_t *arr = realloc(slot->files, c * sizeof(*arr));
            if (!arr) { ok = 0; break; }
            slot->files = arr; slot->cap = c;
        }
        sv_inner_t *in = &slot->files[slot->count];
        memset(in, 0, sizeof(*in));
        snprintf(in->rel, sizeof(in->rel), "%s", child_rel);
        snprintf(in->disk, sizeof(in->disk), "%s/%s", work_root, child_rel);
        if (!sv_mkparent(in->disk)) { ok = 0; break; }
        FILE *fin = fopen(src, "rb");
        FILE *fout = fin ? fopen(in->disk, "wb") : NULL;
        if (!fin || !fout) {
            if (fin) fclose(fin);
            ok = 0;
            break;
        }
        uint8_t buf[65536];
        size_t n;
        uint64_t h = SV_FNV_INIT;
        unsigned long long total = 0;
        while ((n = fread(buf, 1, sizeof(buf), fin)) > 0) {
            h = sv_fnv64_update(h, buf, n);
            total += n;
            sv_copy_progress(n);
            if (fwrite(buf, 1, n, fout) != n) { ok = 0; break; }
        }
        if (ferror(fin)) ok = 0;
        fclose(fin);
        if (fclose(fout) != 0) ok = 0;
        in->size = total;
        in->fnv = h;
        slot->count++;
    }
    closedir(d);
    return ok;
}

// Le param.sfo (raiz ou sce_sys) dos arquivos coletados.
static void sv_export_read_sfo(sv_slot_export_t *slot, int ps4) {
    for (int i = 0; i < slot->count; i++) {
        const char *rel = slot->files[i].rel;
        if (strcasecmp(rel, "param.sfo") &&
            strcasecmp(rel, "sce_sys/param.sfo"))
            continue;
        FILE *f = fopen(slot->files[i].disk, "rb");
        if (!f) return;
        uint8_t buf[65536];
        size_t n = fread(buf, 1, sizeof(buf), f);
        fclose(f);
        slot->has_aid = sv_sfo_read_aid(buf, n, ps4, slot->aid);
        if (!ps4 && n >= 0x660 + 4) {
            memcpy(slot->uid4, buf + 0x660, 4);
            slot->has_uid4 = 1;
        }
        sv_sfo_string(buf, n, "SAVEDATA_DIRECTORY",
                      slot->savedata_directory,
                      sizeof(slot->savedata_directory));
        if (!sv_sfo_string(buf, n, "MAINTITLE", slot->main_title,
                           sizeof(slot->main_title)))
            sv_sfo_string(buf, n, "TITLE", slot->main_title,
                          sizeof(slot->main_title));
        sv_sfo_string(buf, n, "SUBTITLE", slot->sub_title,
                      sizeof(slot->sub_title));
        sv_sfo_string(buf, n, "DETAIL", slot->detail,
                      sizeof(slot->detail));
        unsigned long long v;
        if (sv_sfo_int(buf, n, "SAVEDATA_LIST_PARAM", &v))
            slot->list_param = v;
        else if (sv_sfo_int(buf, n, "USER_PARAM", &v))
            slot->list_param = v;
        if (sv_sfo_int(buf, n, "SAVEDATA_BLOCKS", &v)) slot->blocks = v;
        if (sv_sfo_int(buf, n, "SYSTEM_BLOCKS", &v))
            slot->system_blocks = v;
        return;
    }
}

// Exporta todos os slots de um jogo para a pasta de trabalho.
// Retorna nº de slots ou -1 com err em PT. Original nunca tocado:
// mount da copia staging + umount discard.
static int sv_export_game(const char *uid, const char *title_id, int ps4,
                          const char *work_root,
                          sv_slot_export_t **out, char *err, size_t err_cap) {
    *out = NULL;
    sv_slot_t *slots = NULL;
    int nslots = sv_list_slots(uid, title_id, ps4, &slots);
    if (nslots <= 0) {
        free(slots);
        snprintf(err, err_cap, "nenhum save encontrado para %s neste perfil",
                 title_id);
        return -1;
    }
    sv_slot_export_t *exports = calloc(nslots, sizeof(*exports));
    if (!exports) { free(slots); snprintf(err, err_cap, "sem memória"); return -1; }
    int done = 0;
    for (int i = 0; i < nslots; i++) {
        sv_phase("Saves: abrindo o save de %s, slot %s (%d de %d)..."
                 " pode levar alguns segundos",
                 title_id, slots[i].name, i + 1, nslots);
        g_sv_copied = 0;
        g_sv_copy_tick = 0;
        sv_slot_export_t *ex = &exports[done];
        snprintf(ex->name, sizeof(ex->name), "%s", slots[i].name);
        ex->image_size = slots[i].size;
        char work[PATH_MAX];
        snprintf(work, sizeof(work), "%s/slots/%s", work_root, slots[i].name);
        sv_mkdirs(work);
        // PS5: le o param.sfo REAL do PS5PARAM da imagem original
        // antes de montar (o de dentro do PFS e placeholder zerado).
        uint8_t *real_sfo = NULL;
        int real_len = -1;
        char param_err[256] = "";
        if (!ps4) {
            sv_phase("Saves: lendo os metadados reais (PS5PARAM) do "
                     "slot %s...", slots[i].name);
            real_sfo = malloc(0x8000);
            if (real_sfo) {
                pthread_mutex_lock(&g_save_mtx);
                real_len = save_param_read_sfo(slots[i].image, real_sfo,
                                               0x8000);
                if (real_len < 0)
                    snprintf(param_err, sizeof(param_err), "%s",
                             g_save_err);
                pthread_mutex_unlock(&g_save_mtx);
            } else {
                snprintf(param_err, sizeof(param_err), "sem memória");
            }
            if (real_len > 0 &&
                !sv_sfo_is_real(real_sfo, (size_t)real_len)) {
                snprintf(param_err, sizeof(param_err),
                         "PS5PARAM lido (%d bytes) sem param.sfo real",
                         real_len);
                real_len = -1;
            }
            if (real_len < 0)
                sv_phase("Saves: aviso: não foi possível ler os "
                         "metadados reais (PS5PARAM) do slot %s (%s). "
                         "O backup segue. Para restaurar seu Save, "
                         "abra o jogo ao menos uma vez.",
                         slots[i].name, param_err);
            else
                sv_log("slot %s: PS5PARAM lido, param.sfo real de "
                       "%d bytes", slots[i].name, real_len);
        }
        pthread_mutex_lock(&g_save_mtx);
        int mounted = save_mount_internal(slots[i].image) == 0;
        int ok = mounted && sv_collect_inner(SAVE_MNT, "", work, ex);
        int unmounted = 1;
        if (mounted) unmounted = save_umount_internal(1) == 0;
        pthread_mutex_unlock(&g_save_mtx);
        // Troca o placeholder coletado pelo SFO real na copia de
        // trabalho: o zip carrega o real e o manifesto ganha
        // aid/titulos/blocks/list_param de verdade.
        char replace_err[256] = "";
        if (ok && unmounted && !ps4 && real_len > 0) {
            int replaced = 0;
            for (int j = 0; j < ex->count && !replaced; j++) {
                if (strcasecmp(ex->files[j].rel, "param.sfo") &&
                    strcasecmp(ex->files[j].rel, "sce_sys/param.sfo"))
                    continue;
                FILE *f = fopen(ex->files[j].disk, "wb");
                int wok = f && fwrite(real_sfo, 1, (size_t)real_len, f) ==
                                   (size_t)real_len;
                if (f && fclose(f) != 0) wok = 0;
                if (!wok) {
                    snprintf(replace_err, sizeof(replace_err),
                             "não foi possível gravar o param.sfo real "
                             "na cópia do slot %s", slots[i].name);
                    ok = 0;
                } else {
                    ex->files[j].size = (unsigned long long)real_len;
                    ex->files[j].fnv = sv_fnv64_update(
                        SV_FNV_INIT, real_sfo, (size_t)real_len);
                    ex->param_real = 1;
                    replaced = 1;
                    sv_log("slot %s: %s substituído pelo param.sfo "
                           "real (%d bytes)", slots[i].name,
                           ex->files[j].rel, real_len);
                }
            }
            if (!replaced && ok)
                sv_phase("Saves: aviso: o slot %s não tinha "
                         "sce_sys/param.sfo coletado; os metadados "
                         "reais não entraram no backup. Para restaurar "
                         "seu Save, abra o jogo ao menos uma vez.",
                         slots[i].name);
        }
        free(real_sfo);
        if (replace_err[0]) {
            snprintf(err, err_cap, "%s. Nada foi alterado.",
                     replace_err);
            break;
        }
        if (!mounted) {
            snprintf(err, err_cap,
                     "não foi possível abrir o save %s (%s). Nada foi "
                     "alterado.%s",
                     slots[i].name, g_save_err,
                     strstr(g_save_err, "-2")
                         ? " Tempo esgotado na abertura: reinicie o "
                           "payload e tente de novo." : "");
            break;
        }
        if (!unmounted) {
            snprintf(err, err_cap,
                     "o save %s não fechou direito; reinicie o console. "
                     "O original não foi alterado.", slots[i].name);
            break;
        }
        if (!ok || ex->count == 0) {
            snprintf(err, err_cap,
                     "falha ao copiar os arquivos do slot %s. "
                     "Nada foi alterado.", slots[i].name);
            break;
        }
        sv_export_read_sfo(ex, ps4);
        sv_log("slot %s exportado: %d arquivos, %llu MB, "
               "param_real=%d titulo='%s' blocks=%llu list_param=%llu",
               slots[i].name, ex->count,
               g_sv_copied / (1024 * 1024), ex->param_real,
               ex->main_title, ex->blocks, ex->list_param);
        done++;
    }
    free(slots);
    if (done != nslots) {
        sv_export_free(exports, nslots);
        return -1;
    }
    *out = exports;
    return done;
}

// Manifesto JSON (formato v1 documentado no topo).
static char *sv_manifest_json(const char *uid, const char *title_id,
                              const char *game, int ps4,
                              sv_slot_export_t *slots, int nslots,
                              uint64_t overall_hash) {
    size_t cap = 65536, len = 0;
    char *buf = malloc(cap);
    if (!buf) return NULL;
    char egame[600], aid_hex[17] = "";
    cloud_json_escape_into(egame, sizeof(egame), game);
    for (int i = 0; i < nslots; i++)
        if (slots[i].has_aid) {
            for (int k = 0; k < 8; k++)
                snprintf(aid_hex + k * 2, 3, "%02x", slots[i].aid[k]);
            break;
        }
#define SV_ADD(...) do { \
        if (len + 4096 > cap) { \
            char *nb = realloc(buf, cap * 2); \
            if (!nb) { free(buf); return NULL; } \
            buf = nb; cap *= 2; \
        } \
        len += (size_t)snprintf(buf + len, cap - len, __VA_ARGS__); \
    } while (0)
    SV_ADD("{\"format\":%d,\"kind\":\"save-backup\",\"portable\":true,\"snapshots_ignorados\":true,"
           "\"title_id\":\"%s\",\"game\":\"%s\",\"uid\":\"%s\","
           "\"account_id\":\"%s\",\"ps4\":%s,\"created\":%ld,"
           "\"hash\":\"%016llx\",\"slots\":[",
           SV_FORMAT, title_id, egame, uid, aid_hex,
           ps4 ? "true" : "false", (long)time(NULL),
           (unsigned long long)overall_hash);
    for (int i = 0; i < nslots; i++) {
        char edir[400];
        cloud_json_escape_into(edir, sizeof(edir),
                               slots[i].savedata_directory);
        char emain[400], esub[400], edet[800];
        cloud_json_escape_into(emain, sizeof(emain), slots[i].main_title);
        cloud_json_escape_into(esub, sizeof(esub), slots[i].sub_title);
        cloud_json_escape_into(edet, sizeof(edet), slots[i].detail);
        SV_ADD("%s{\"name\":\"%s\",\"image_size\":%llu,"
               "\"savedata_directory\":\"%s\",\"main_title\":\"%s\","
               "\"sub_title\":\"%s\",\"detail\":\"%s\","
               "\"list_param\":%llu,\"blocks\":%llu,"
               "\"system_blocks\":%llu,\"ps5param\":%s,\"files\":[",
               i ? "," : "", slots[i].name, slots[i].image_size, edir,
               emain, esub, edet, slots[i].list_param, slots[i].blocks,
               slots[i].system_blocks,
               slots[i].param_real ? "true" : "false");
        for (int j = 0; j < slots[i].count; j++) {
            char erel[1200];
            cloud_json_escape_into(erel, sizeof(erel), slots[i].files[j].rel);
            SV_ADD("%s{\"path\":\"%s\",\"size\":%llu,\"fnv\":\"%016llx\"}",
                   j ? "," : "", erel, slots[i].files[j].size,
                   (unsigned long long)slots[i].files[j].fnv);
        }
        SV_ADD("]}");
    }
    SV_ADD("]}");
#undef SV_ADD
    return buf;
}

static uint64_t sv_overall_hash(sv_slot_export_t *slots, int nslots) {
    uint64_t h = SV_FNV_INIT;
    for (int i = 0; i < nslots; i++) {
        h = sv_fnv64_update(h, (const uint8_t *)slots[i].name,
                            strlen(slots[i].name));
        for (int j = 0; j < slots[i].count; j++) {
            h = sv_fnv64_update(h, (const uint8_t *)slots[i].files[j].rel,
                                strlen(slots[i].files[j].rel));
            uint8_t b[8];
            for (int k = 0; k < 8; k++)
                b[k] = (uint8_t)(slots[i].files[j].fnv >> (8 * k));
            h = sv_fnv64_update(h, b, 8);
        }
    }
    return h;
}

// Monta o zip portatil a partir da exportacao. Retorna 1 ok.
static void sv_zip_progress(unsigned long long done,
                            unsigned long long total) {
    static unsigned long long last_pct = 999;
    unsigned long long pct = total ? done * 100 / total : 100;
    if (pct == last_pct) return;
    last_pct = pct;
    char line[640];
    snprintf(line, sizeof(line), "Saves: compactando o backup... %llu%%",
             pct);
    sv_set_line(line);
}

static int sv_build_zip(const char *uid, const char *title_id,
                        const char *game, int ps4,
                        sv_slot_export_t *slots, int nslots,
                        const char *zip_path) {
    uint64_t hash = sv_overall_hash(slots, nslots);
    char *manifest = sv_manifest_json(uid, title_id, game, ps4,
                                      slots, nslots, hash);
    if (!manifest) return 0;
    int total_files = 0;
    for (int i = 0; i < nslots; i++) total_files += slots[i].count;
    sv_zip_entry_t *entries = calloc(total_files + 1, sizeof(*entries));
    if (!entries) { free(manifest); return 0; }
    int n = 0;
    snprintf(entries[n].arc, sizeof(entries[n].arc), "manifest.json");
    entries[n].mem = (const uint8_t *)manifest;
    entries[n].mem_len = strlen(manifest);
    n++;
    for (int i = 0; i < nslots; i++)
        for (int j = 0; j < slots[i].count; j++) {
            snprintf(entries[n].arc, sizeof(entries[n].arc), "slots/%s/%s",
                     slots[i].name, slots[i].files[j].rel);
            snprintf(entries[n].disk, sizeof(entries[n].disk), "%s",
                     slots[i].files[j].disk);
            n++;
        }
    sv_phase("Saves: compactando o backup de %s...", game);
    char part[PATH_MAX];
    snprintf(part, sizeof(part), "%s.part", zip_path);
    sv_mkparent(part);
    FILE *out = fopen(part, "wb");
    int ok = out && sv_zip_write(out, entries, n, sv_zip_progress);
    if (out && fclose(out) != 0) ok = 0;
    if (ok) ok = rename(part, zip_path) == 0;
    if (!ok) unlink(part);
    free(entries);
    free(manifest);
    return ok;
}

// ---------- Drive (pasta propria, separada dos trofeus) ----------

// Prepara a pasta PS5-Save-Backups e lista o conteudo (g_remote e
// compartilhado com o sync de trofeus, mas o uso e sequencial:
// cada fluxo prepara a SUA pasta antes de listar/enviar).
static int sv_drive_prepare(cloud_provider_t *pr) {
    static char resp[262144];
    char q[512], eq[1600], url[2200];
    long http = 0;
    snprintf(q, sizeof(q),
             "name='%s' and mimeType='application/vnd.google-apps.folder' "
             "and trashed=false", SV_DRIVE_FOLDER);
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
        char body[256];
        snprintf(body, sizeof(body),
                 "{\"name\":\"%s\",\"mimeType\":"
                 "\"application/vnd.google-apps.folder\"}", SV_DRIVE_FOLDER);
        if (!cloud_api(pr, "https://www.googleapis.com/drive/v3/files",
                       "POST", body, strlen(body), "application/json",
                       resp, sizeof(resp), &http, NULL, 0))
            return 0;
        if (http == 401) return -1;
        if ((http != 200 && http != 201) ||
            !cloud_json_string(resp, "id", pr->folder_id,
                               sizeof(pr->folder_id))) {
            cloud_provider_http_error(pr,
                "não conseguiu criar a pasta de saves", http, resp);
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
                 "&fields=nextPageToken,files(id,name,size)&pageSize=1000%s",
                 eq, et);
        if (!cloud_api(pr, url, NULL, NULL, 0, NULL,
                       resp, sizeof(resp), &http, NULL, 0))
            return 0;
        if (http == 401) return -1;
        if (http != 200) {
            cloud_provider_http_error(pr,
                "não conseguiu listar a pasta de saves", http, resp);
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

// Envia o zip local para PS5-Save-Backups em fluxo (sem teto de
// memoria). Nunca sobrescreve: mesmo nome+tamanho = ja esta la;
// nome igual com tamanho diferente ganha irmao _console.
// Retorna 1 enviado/ja estava, 0 falha (err PT), -1 sem conta.
static void sv_upload_progress(unsigned long long done,
                               unsigned long long total) {
    static long tick = 0;
    long now = (long)time(NULL);
    if (now == tick) return;
    tick = now;
    unsigned long long pct = total ? done * 100 / total : 0;
    char line[640];
    snprintf(line, sizeof(line),
             "Saves: enviando para o Google Drive... %llu%% (%llu de %llu MB)",
             pct, done / (1024 * 1024), total / (1024 * 1024));
    sv_set_line(line);
}

static int sv_drive_upload_inner(const char *zip_path, const char *zip_name,
                           char *err, size_t err_cap) {
    cloud_provider_t pr;
    memset(&pr, 0, sizeof(pr));
    pr.id = "google";
    pr.label = "Google Drive";
    if (!cloud_tokens_load(&pr.tok)) return -1;
    if (!cloud_ensure_access(&pr.tok)) {
        snprintf(err, err_cap, "login do Google expirou; conecte de novo "
                               "na aba Nuvem");
        return 0;
    }
    sv_phase("Saves: preparando a pasta %s no Google Drive...",
             SV_DRIVE_FOLDER);
    int r = sv_drive_prepare(&pr);
    if (r == -1) {
        pr.tok.expires_at = 0;
        cloud_tokens_save(&pr.tok);
        if (cloud_ensure_access(&pr.tok)) r = sv_drive_prepare(&pr);
    }
    if (r != 1) {
        snprintf(err, err_cap, "%s",
                 pr.error[0] ? pr.error : "o Drive não respondeu");
        return 0;
    }
    struct stat st;
    if (stat(zip_path, &st) != 0) {
        snprintf(err, err_cap, "o zip local sumiu antes do envio");
        return 0;
    }
    char cloud_name[256];
    int already = 0;
    cloud_pick_name(zip_name, (size_t)st.st_size, cloud_name,
                    sizeof(cloud_name), &already);
    if (already) {
        sv_log("drive: %s ja estava la (%lld bytes)", cloud_name,
               (long long)st.st_size);
        return 1;
    }
    static char resp[65536];
    char ename[600], body[1200], location[1024] = "";
    long http = 0;
    cloud_json_escape_into(ename, sizeof(ename), cloud_name);
    snprintf(body, sizeof(body),
             "{\"name\":\"%s\",\"parents\":[\"%s\"],"
             "\"mimeType\":\"application/zip\"}", ename, pr.folder_id);
    if (!cloud_api(&pr,
                   "https://www.googleapis.com/upload/drive/v3/files"
                   "?uploadType=resumable",
                   "POST", body, strlen(body), "application/json",
                   resp, sizeof(resp), &http, location, sizeof(location)) ||
        (http != 200 && http != 201) || !location[0]) {
        if (pr.error[0]) snprintf(err, err_cap, "%s", pr.error);
        else cloud_provider_http_error(&pr, "o Drive recusou o envio",
                                       http, resp),
             snprintf(err, err_cap, "%s", pr.error);
        return 0;
    }
    FILE *f = fopen(zip_path, "rb");
    if (!f) {
        snprintf(err, err_cap, "não foi possível ler o zip local");
        return 0;
    }
    sv_phase("Saves: enviando %s para o Google Drive (%lld MB)...",
             cloud_name, (long long)(st.st_size / (1024 * 1024)));
    CURLcode res = cloud_http_ex_file_progress(location, f,
                                      (unsigned long long)st.st_size,
                                      "application/zip", pr.tok.access,
                                      resp, sizeof(resp), &http, 1800,
                                      sv_upload_progress);
    fclose(f);
    if (res != CURLE_OK) {
        snprintf(err, err_cap, "sem conexão durante o envio (curl %d)",
                 (int)res);
        return 0;
    }
    if (http != 200 && http != 201) {
        cloud_provider_http_error(&pr, "o Drive recusou o arquivo",
                                  http, resp);
        snprintf(err, err_cap, "%s", pr.error);
        return 0;
    }
    cloud_remote_add(cloud_name, (long long)st.st_size);
    sv_log("drive: enviado %s (%lld bytes)", cloud_name,
           (long long)st.st_size);
    return 1;
}

static int sv_drive_upload(const char *zip_path, const char *zip_name,
                           char *err, size_t err_cap) {
    pthread_mutex_lock(&g_drive_mtx);
    int r = sv_drive_upload_inner(zip_path, zip_name, err, err_cap);
    pthread_mutex_unlock(&g_drive_mtx);
    return r;
}

// ---------- apagar backup de save (local + Drive) ----------
// Drive primeiro: se a nuvem recusar, o zip local fica para tentar
// de novo. Sem conta ou sem arquivo na nuvem, apaga so o local e o
// status diz exatamente o que aconteceu em cada lugar.

// 1 = sessao pronta; 0 = falha (err PT); -1 = sem conta conectada.
static int sv_drive_session(cloud_provider_t *pr, char *err, size_t err_cap) {
    memset(pr, 0, sizeof(*pr));
    pr->id = "google";
    pr->label = "Google Drive";
    if (!cloud_tokens_load(&pr->tok)) return -1;
    if (!cloud_ensure_access(&pr->tok)) {
        snprintf(err, err_cap, "login do Google expirou; conecte de novo "
                               "na aba Nuvem");
        return 0;
    }
    int r = sv_drive_prepare(pr);
    if (r == -1) {
        pr->tok.expires_at = 0;
        cloud_tokens_save(&pr->tok);
        if (cloud_ensure_access(&pr->tok)) r = sv_drive_prepare(pr);
    }
    if (r != 1) {
        snprintf(err, err_cap, "%s",
                 pr->error[0] ? pr->error : "o Drive não respondeu");
        return 0;
    }
    return 1;
}

// Apaga da nuvem o arquivo (e variantes _console) deste zip.
// *found = quantos existiam. 1 = ok; 0 = falha (err PT).
static int sv_drive_delete_zip(cloud_provider_t *pr, const char *zip_name,
                               int *found, char *err, size_t err_cap) {
    *found = 0;
    for (int i = 0; i < g_remote_count[0]; i++) {
        cloud_remote_t *r = &g_remote[0][i];
        if (!r->name[0] || !r->id[0]) continue;
        if (!sv_remote_variant_of(r->name, zip_name)) continue;
        (*found)++;
        char url[512], resp[4096];
        long http = 0;
        snprintf(url, sizeof(url),
                 "https://www.googleapis.com/drive/v3/files/%s", r->id);
        if (!cloud_api(pr, url, "DELETE", NULL, 0, NULL,
                       resp, sizeof(resp), &http, NULL, 0) ||
            (http != 200 && http != 204 && http != 404)) {
            if (pr->error[0]) snprintf(err, err_cap, "%s", pr->error);
            else {
                cloud_provider_http_error(pr, "o Drive recusou apagar",
                                          http, resp);
                snprintf(err, err_cap, "%s", pr->error);
            }
            return 0;
        }
        sv_log("drive: apagado %s", r->name);
        r->name[0] = '\0';
        r->id[0] = '\0';
    }
    return 1;
}

// drive_state: 1 apagado da nuvem, 0 nao estava na nuvem,
// -1 sem conta (so local). 1 = apagado; 0 = falha (err PT).
static int sv_delete_backup_inner(const char *zip_name, int *drive_state,
                            char *err, size_t err_cap) {
    *drive_state = 0;
    cloud_provider_t pr;
    int sess = sv_drive_session(&pr, err, err_cap);
    if (sess == 0) return 0;          // nuvem recusou: mantem o local
    if (sess == -1) *drive_state = -1;
    else {
        int found = 0;
        if (!sv_drive_delete_zip(&pr, zip_name, &found, err, err_cap))
            return 0;                  // idem: local preservado
        *drive_state = found ? 1 : 0;
    }
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", SV_DIR, zip_name);
    if (unlink(path) != 0 && errno != ENOENT) {
        snprintf(err, err_cap, "não foi possível apagar o zip do console");
        return 0;
    }
    sv_log("backup apagado: %s (drive=%d)", zip_name, *drive_state);
    return 1;
}

static int sv_delete_backup(const char *zip_name, int *drive_state,
                            char *err, size_t err_cap) {
    pthread_mutex_lock(&g_drive_mtx);
    int r = sv_delete_backup_inner(zip_name, drive_state, err, err_cap);
    pthread_mutex_unlock(&g_drive_mtx);
    return r;
}

// Limpeza de anteriores (escolha do usuario ao criar): apaga local +
// nuvem os backups do mesmo jogo/perfil, exceto o novo e os de
// seguranca. So roda DEPOIS do novo subir. Retorna quantos apagou;
// *failed conta os que ficaram.
static int sv_prune_previous(const char *uid, const char *title_id,
                             const char *keep_zip, int *failed) {
    *failed = 0;
    int deleted = 0;
    char names[128][256];
    int n = 0;
    DIR *bd = opendir(SV_DIR);
    struct dirent *be;
    while (bd && (be = readdir(bd)) && n < 128) {
        if (!sv_backup_local_matches(be->d_name, title_id, uid)) continue;
        if (!strcmp(be->d_name, keep_zip)) continue;
        if (sv_backup_is_safety(be->d_name)) continue;
        snprintf(names[n], sizeof(names[n]), "%s", be->d_name);
        n++;
    }
    if (bd) closedir(bd);
    for (int i = 0; i < n; i++) {
        int ds = 0;
        char err[512] = "";
        sv_phase("Saves: apagando backup anterior %s (%d de %d)...",
                 names[i], i + 1, n);
        if (sv_delete_backup(names[i], &ds, err, sizeof(err))) deleted++;
        else {
            (*failed)++;
            sv_log("limpeza: nao apagou %s: %s", names[i], err);
        }
    }
    // Anteriores que so existem na nuvem (local ja apagado antes).
    cloud_provider_t pr;
    char err[512] = "";
    pthread_mutex_lock(&g_drive_mtx);
    if (sv_drive_session(&pr, err, sizeof(err)) == 1) {
        for (int i = 0; i < g_remote_count[0]; i++) {
            cloud_remote_t *r = &g_remote[0][i];
            if (!r->name[0] || !r->id[0]) continue;
            // Remoto so com nome antigo: no novo o perfil nao esta
            // no nome, e apagar o de outro perfil seria errado. Os
            // novos locais ja sairam com suas variantes acima.
            if (!sv_backup_legacy_matches(r->name, title_id, uid)) continue;
            if (sv_remote_variant_of(r->name, keep_zip)) continue;
            if (sv_backup_is_safety(r->name)) continue;
            char rname[256];
            snprintf(rname, sizeof(rname), "%s", r->name);
            int found = 0;
            if (sv_drive_delete_zip(&pr, rname, &found, err, sizeof(err)))
                deleted += found;
            else {
                (*failed)++;
                sv_log("limpeza nuvem: nao apagou %s: %s", rname, err);
                break;
            }
        }
    }
    pthread_mutex_unlock(&g_drive_mtx);
    return deleted;
}

// ---------- backup manual de um jogo ----------

typedef struct {
    char uid[9], title_id[10];
    int ps4;
    int safety_only;      // backup de seguranca pre-restauracao
    int delete_only;      // apagar restore_zip (local + Drive)
    int prune_previous;   // apos subir, apagar anteriores do jogo
    char restore_zip[256]; // restaurar/apagar este zip
} sv_job_t;

// Zipa uma exportacao ja feita. Retorna 1 e o nome do zip.
static int sv_zip_exported(const char *uid, const char *title_id,
                           const char *game, int ps4,
                           sv_slot_export_t *slots, int nslots,
                           const char *suffix,
                           char *zip_name_out, size_t zip_name_cap,
                           uint64_t *hash_out,
                           char *err, size_t err_cap) {
    (void)uid;
    int safety = suffix && strstr(suffix, "seguranca") != NULL;
    long now = (long)time(NULL);
    char zip_name[256], zip_path[PATH_MAX];
    // "Nome do jogo - PPSA01467 - 2026-12-31 - 18h29 - save.zip"
    backup_zip_name(game, title_id, now, kind_word_save(), safety, 0,
                    zip_name, sizeof(zip_name));
    snprintf(zip_path, sizeof(zip_path), "%s/%s", SV_DIR, zip_name);
    // Colisao no mesmo minuto (outro perfil/backup): irmao com
    // segundos, depois numerado. Nunca sobrescreve zip existente.
    if (file_exists(zip_path)) {
        backup_zip_name(game, title_id, now, kind_word_save(), safety, 1,
                        zip_name, sizeof(zip_name));
        snprintf(zip_path, sizeof(zip_path), "%s/%s", SV_DIR, zip_name);
    }
    for (int t = 2; t < 20 && file_exists(zip_path); t++) {
        char base[256];
        backup_zip_name(game, title_id, now, kind_word_save(), safety, 1,
                        base, sizeof(base));
        size_t bl = strlen(base);
        if (bl > 4) base[bl - 4] = '\0';
        snprintf(zip_name, sizeof(zip_name), "%s - %d.zip", base, t);
        snprintf(zip_path, sizeof(zip_path), "%s/%s", SV_DIR, zip_name);
    }
    if (file_exists(zip_path)) {
        snprintf(err, err_cap,
                 "ja existe um backup com o nome %s; nada foi "
                 "sobrescrito.", zip_name);
        return 0;
    }
    g_sv_last_param_warn = 0;
    if (!ps4)
        for (int i = 0; i < nslots; i++)
            if (!slots[i].param_real) g_sv_last_param_warn = 1;
    if (g_sv_last_param_warn)
        sv_phase("Saves: aviso: este backup de %s ficou sem os "
                 "metadados reais (PS5PARAM) de algum slot. "
                 "Para restaurar seu Save, abra o jogo ao "
                 "menos uma vez.", title_id);
    int ok = sv_build_zip(uid, title_id, game, ps4, slots, nslots, zip_path);
    uint64_t hash = sv_overall_hash(slots, nslots);
    if (!ok) {
        snprintf(err, err_cap,
                 "falha ao montar o zip do backup. Nada foi alterado.");
        return 0;
    }
    sv_log("backup %s uid=%s ps4=%d slots=%d hash=%016llx",
           zip_name, uid, ps4, nslots, (unsigned long long)hash);
    snprintf(zip_name_out, zip_name_cap, "%s", zip_name);
    if (hash_out) *hash_out = hash;
    return 1;
}

// Exporta + zipa. Retorna 1 e o nome do zip em zip_name_out.
static int sv_do_backup(const char *uid, const char *title_id, int ps4,
                        const char *suffix, const char *work_root,
                        char *zip_name_out, size_t zip_name_cap,
                        char *err, size_t err_cap) {
    if (find_running_game_app(title_id)) {
        snprintf(err, err_cap,
                 "%s está em execução. Feche o jogo e tente de novo — "
                 "save aberto não é copiado.", title_id);
        return 0;
    }
    char game[256];
    sv_game_name(title_id, game, sizeof(game));
    sv_mkdirs(SV_DIR);
    sv_rmtree(work_root);
    sv_mkdirs(work_root);
    sv_slot_export_t *slots = NULL;
    int nslots = sv_export_game(uid, title_id, ps4, work_root,
                                &slots, err, err_cap);
    if (nslots < 0) {
        sv_rmtree(work_root);
        return 0;
    }
    int ok = sv_zip_exported(uid, title_id, game, ps4, slots, nslots,
                             suffix, zip_name_out, zip_name_cap,
                             NULL, err, err_cap);
    sv_export_free(slots, nslots);
    sv_rmtree(work_root);
    return ok;
}

// ---------- restauracao (slot existente, etapa 1) ----------

// Apaga os arquivos internos do mount que nao estao no backup.
static int sv_prune_inner(const char *mount_root, const char *rel,
                          sv_inner_t *keep, int keep_count) {
    char dir[PATH_MAX];
    snprintf(dir, sizeof(dir), "%s%s%s", mount_root, rel[0] ? "/" : "", rel);
    DIR *d = opendir(dir);
    if (!d) return 1;
    int ok = 1;
    struct dirent *e;
    while (ok && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char child_rel[512], p[PATH_MAX];
        snprintf(child_rel, sizeof(child_rel), "%s%s%s",
                 rel, rel[0] ? "/" : "", e->d_name);
        snprintf(p, sizeof(p), "%s/%s", mount_root, child_rel);
        struct stat st;
        if (stat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            ok = sv_prune_inner(mount_root, child_rel, keep, keep_count);
            rmdir(p);   // so sai se ficou vazia
            continue;
        }
        int wanted = 0;
        for (int i = 0; i < keep_count; i++)
            if (!strcmp(keep[i].rel, child_rel)) { wanted = 1; break; }
        if (!wanted && unlink(p) != 0) ok = 0;
    }
    closedir(d);
    return ok;
}

// Copia os arquivos extraidos para dentro do mount.
static int sv_copy_in(sv_inner_t *files, int count) {
    for (int i = 0; i < count; i++) {
        char dst[PATH_MAX];
        snprintf(dst, sizeof(dst), "%s/%s", SAVE_MNT, files[i].rel);
        if (!sv_mkparent(dst)) return 0;
        if (copy_file(files[i].disk, dst) != 0) return 0;
    }
    return 1;
}

// Hash dos arquivos internos atuais do mount, na ordem do manifesto.
static int sv_verify_inner(sv_inner_t *files, int count,
                           const char *skip_rel) {
    for (int i = 0; i < count; i++) {
        if (skip_rel && !strcasecmp(files[i].rel, skip_rel)) continue;
        char p[PATH_MAX];
        snprintf(p, sizeof(p), "%s/%s", SAVE_MNT, files[i].rel);
        FILE *f = fopen(p, "rb");
        if (!f) return 0;
        uint8_t buf[65536];
        size_t n;
        uint64_t h = SV_FNV_INIT;
        unsigned long long total = 0;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
            h = sv_fnv64_update(h, buf, n);
            total += n;
        }
        fclose(f);
        if (h != files[i].fnv || total != files[i].size) return 0;
    }
    return 1;
}

// Extrai o zip para o trabalho e le o manifesto. Preenche slots
// (arquivos com disk=extraido). Retorna nº de slots ou -1.
static int sv_extract_backup(const char *zip_path, const char *work_root,
                             char *title_out, size_t title_cap,
                             int *ps4_out,
                             sv_slot_export_t **out,
                             char *err, size_t err_cap) {
    *out = NULL;
    char *manifest = sv_zip_read_entry(zip_path, "manifest.json", 4 << 20);
    if (!manifest) {
        snprintf(err, err_cap, "esse zip não tem manifest.json de save");
        return -1;
    }
    long format = 0;
    char kind[64] = "", title_id[16] = "";
    cloud_json_number(manifest, "format", &format);
    cloud_json_string(manifest, "kind", kind, sizeof(kind));
    cloud_json_string(manifest, "title_id", title_id, sizeof(title_id));
    if (format != SV_FORMAT || strcmp(kind, "save-backup") ||
        !sv_title_ok(title_id)) {
        free(manifest);
        snprintf(err, err_cap,
                 "esse zip não é um backup de save do Autosync PS5");
        return -1;
    }
    snprintf(title_out, title_cap, "%s", title_id);
    *ps4_out = strstr(manifest, "\"ps4\":true") != NULL;

    sv_zip_item_t *items = NULL;
    int nitems = sv_zip_list(zip_path, &items);
    if (nitems < 0) {
        free(manifest);
        snprintf(err, err_cap, "não foi possível ler o zip do backup");
        return -1;
    }
    // Agrupa por slot a partir dos caminhos slots/<slot>/<rel>
    sv_slot_export_t *slots = NULL;
    int nslots = 0, cap = 0, ok = 1;
    for (int i = 0; i < nitems && ok; i++) {
        const char *arc = items[i].arc;
        if (!strcmp(arc, "manifest.json")) continue;
        if (strncmp(arc, "slots/", 6)) { ok = 0; break; }
        const char *rest = arc + 6;
        const char *slash = strchr(rest, '/');
        if (!slash || slash == rest) { ok = 0; break; }
        char slot_name[128];
        size_t sn = (size_t)(slash - rest);
        if (sn >= sizeof(slot_name)) { ok = 0; break; }
        memcpy(slot_name, rest, sn);
        slot_name[sn] = '\0';
        const char *rel = slash + 1;
        if (!sv_name_ok(slot_name) || !sv_path_safe(rel)) { ok = 0; break; }
        int si = -1;
        for (int k = 0; k < nslots; k++)
            if (!strcmp(slots[k].name, slot_name)) { si = k; break; }
        if (si < 0) {
            if (nslots == cap) {
                int c = cap ? cap * 2 : 4;
                sv_slot_export_t *arr = realloc(slots, c * sizeof(*arr));
                if (!arr) { ok = 0; break; }
                slots = arr; cap = c;
            }
            si = nslots++;
            memset(&slots[si], 0, sizeof(slots[si]));
            snprintf(slots[si].name, sizeof(slots[si].name), "%s", slot_name);
        }
        sv_slot_export_t *slot = &slots[si];
        if (slot->count == slot->cap) {
            int c = slot->cap ? slot->cap * 2 : 32;
            sv_inner_t *arr = realloc(slot->files, c * sizeof(*arr));
            if (!arr) { ok = 0; break; }
            slot->files = arr; slot->cap = c;
        }
        sv_inner_t *in = &slot->files[slot->count];
        memset(in, 0, sizeof(*in));
        snprintf(in->rel, sizeof(in->rel), "%s", rel);
        snprintf(in->disk, sizeof(in->disk), "%s/slots/%s/%s",
                 work_root, slot_name, rel);
        in->size = items[i].size;
        if (!sv_mkparent(in->disk) ||
            !sv_zip_extract_one(zip_path, &items[i], in->disk)) {
            ok = 0;
            break;
        }
        // fnv do arquivo extraido (confere com o manifesto abaixo)
        FILE *f = fopen(in->disk, "rb");
        if (!f) { ok = 0; break; }
        uint8_t buf[65536];
        size_t n;
        uint64_t h = SV_FNV_INIT;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
            h = sv_fnv64_update(h, buf, n);
        fclose(f);
        in->fnv = h;
        slot->count++;
    }
    free(items);
    if (!ok || nslots == 0) {
        sv_export_free(slots, nslots);
        free(manifest);
        snprintf(err, err_cap,
                 "o zip do backup está danificado ou fora do formato");
        return -1;
    }
    // Metadados por slot do manifesto (image_size p/ criar a imagem
    // na etapa 2; titulos/blocks p/ o savedata.db). Backup antigo sem
    // os campos novos: cai para o param.sfo extraido (lido abaixo).
    {
        const char *mcursor = manifest;
        for (int i = 0; i < nslots; i++) {
            char needle[200], ename[400];
            cloud_json_escape_into(ename, sizeof(ename), slots[i].name);
            snprintf(needle, sizeof(needle), "\"name\":\"%s\"", ename);
            const char *mp = strstr(mcursor, needle);
            if (!mp) break;
            mcursor = mp + strlen(needle);
            long v;
            if (cloud_json_number(mp, "image_size", &v) && v > 0)
                slots[i].image_size = (unsigned long long)v;
            cloud_json_string(mp, "savedata_directory",
                              slots[i].savedata_directory,
                              sizeof(slots[i].savedata_directory));
            cloud_json_string(mp, "main_title", slots[i].main_title,
                              sizeof(slots[i].main_title));
            cloud_json_string(mp, "sub_title", slots[i].sub_title,
                              sizeof(slots[i].sub_title));
            cloud_json_string(mp, "detail", slots[i].detail,
                              sizeof(slots[i].detail));
            if (cloud_json_number(mp, "list_param", &v))
                slots[i].list_param = (unsigned long long)v;
            if (cloud_json_number(mp, "blocks", &v))
                slots[i].blocks = (unsigned long long)v;
            if (cloud_json_number(mp, "system_blocks", &v))
                slots[i].system_blocks = (unsigned long long)v;
        }
    }
    // Confere cada fnv contra o manifesto (busca "path":"...","size":N,
    // "fnv":"hex" — o manifesto e nosso, formato estavel).
    const char *cursor = manifest;
    for (int i = 0; i < nslots && ok; i++) {
        sv_export_read_sfo(&slots[i], *ps4_out);
        for (int j = 0; j < slots[i].count; j++) {
            char needle[700], erel[1200];
            cloud_json_escape_into(erel, sizeof(erel), slots[i].files[j].rel);
            snprintf(needle, sizeof(needle), "\"path\":\"%s\"", erel);
            // cursor avanca: slots diferentes podem ter o mesmo nome
            // de arquivo interno com conteudos diferentes.
            const char *p = strstr(cursor, needle);
            if (p) cursor = p + strlen(needle);
            char fnv_hex[32] = "";
            if (!p || !cloud_json_string(p, "fnv", fnv_hex, sizeof(fnv_hex))) {
                ok = 0;
                break;
            }
            uint64_t want = strtoull(fnv_hex, NULL, 16);
            if (want != slots[i].files[j].fnv) { ok = 0; break; }
        }
    }
    free(manifest);
    if (!ok) {
        sv_export_free(slots, nslots);
        snprintf(err, err_cap,
                 "o backup não confere com o manifesto (arquivo danificado)");
        return -1;
    }
    // Backup antigo pode trazer snapshot sce_bu: nao restaura.
    int kept = 0;
    for (int i = 0; i < nslots; i++) {
        if (sv_is_snapshot(slots[i].name)) {
            free(slots[i].files);
            continue;
        }
        if (kept != i) slots[kept] = slots[i];
        kept++;
    }
    if (!kept) {
        free(slots);
        snprintf(err, err_cap,
                 "esse backup só tem snapshots do sistema, nenhum save");
        return -1;
    }
    *out = slots;
    return kept;
}

static int sv_do_restore(const char *uid, const char *zip_name,
                         char *err, size_t err_cap) {
    char zip_path[PATH_MAX];
    snprintf(zip_path, sizeof(zip_path), "%s/%s", SV_DIR, zip_name);
    if (!file_exists(zip_path)) {
        snprintf(err, err_cap, "backup %s não encontrado no console",
                 zip_name);
        return 0;
    }
    sv_phase("Saves: lendo o backup %s...", zip_name);
    sv_mkdirs(SV_DIR);
    sv_rmtree(SV_WORK);
    sv_mkdirs(SV_WORK);
    char title_id[16] = "";
    int ps4 = 0;
    sv_slot_export_t *slots = NULL;
    int nslots = sv_extract_backup(zip_path, SV_WORK, title_id,
                                   sizeof(title_id), &ps4, &slots,
                                   err, err_cap);
    if (nslots < 0) {
        sv_rmtree(SV_WORK);
        return 0;
    }
    if (find_running_game_app(title_id)) {
        snprintf(err, err_cap,
                 "%s está em execução. Feche o jogo e tente de novo.",
                 title_id);
        sv_export_free(slots, nslots);
        sv_rmtree(SV_WORK);
        return 0;
    }
    // v1.2.5: requisito documentado (provado no console): sem slot
    // existente o jogo nao reconhece save restaurado do zero.
    sv_slot_t *current = NULL;
    int ncurrent = sv_list_slots(uid, title_id, ps4, &current);
    int nmissing = 0;
    for (int i = 0; i < nslots; i++) {
        int found = 0;
        for (int k = 0; k < ncurrent; k++)
            if (!strcmp(current[k].name, slots[i].name)) { found = 1; break; }
        if (!found) nmissing++;
    }
    if (nmissing) {
        free(current);
        sv_export_free(slots, nslots);
        sv_rmtree(SV_WORK);
        snprintf(err, err_cap,
                 "Para restaurar seu Save, abra o jogo ao "
                 "menos uma vez. Nada foi alterado.");
        sv_log("restore %s: %d slot(s) sem save no console; "
               "requisito informado, nada alterado",
               title_id, nmissing);
        return 0;
    }
    sv_phase("Saves: backup de segurança do estado atual de %s...",
             title_id);
    // Backup de seguranca do estado atual (portatil, local).
    char safety_name[200] = "", safety_err[512] = "";
    if (ncurrent > 0 &&
        !sv_do_backup(uid, title_id, ps4, "_seguranca",
                      SV_WORK "/safety-export",
                      safety_name, sizeof(safety_name),
                      safety_err, sizeof(safety_err))) {
        snprintf(err, err_cap,
                 "não foi possível fazer o backup de segurança antes de "
                 "restaurar (%s). Nada foi alterado.", safety_err);
        free(current);
        sv_export_free(slots, nslots);
        sv_rmtree(SV_WORK);
        return 0;
    }
    // AID/UID alvo: lidos do param.sfo atual (via export de seguranca
    // ja apagado do trabalho; relemos montando nao — usamos o zip de
    // seguranca extraido rapidamente).
    uint8_t target_aid[8] = {0};
    uint8_t target_uid4[4] = {0};
    int has_target_aid = 0, has_target_uid4 = 0;
    if (safety_name[0]) {
        char safety_path[PATH_MAX], stitle[16];
        int sps4 = 0;
        snprintf(safety_path, sizeof(safety_path), "%s/%s",
                 SV_DIR, safety_name);
        sv_slot_export_t *ss = NULL;
        char serr[256];
        sv_mkdirs(SV_WORK "/safety");
        int ns = sv_extract_backup(safety_path, SV_WORK "/safety",
                                   stitle, sizeof(stitle), &sps4, &ss,
                                   serr, sizeof(serr));
        if (ns > 0) {
            for (int i = 0; i < ns; i++) {
                if (ss[i].has_aid && !has_target_aid) {
                    memcpy(target_aid, ss[i].aid, 8);
                    has_target_aid = 1;
                }
                if (ss[i].has_uid4 && !has_target_uid4) {
                    memcpy(target_uid4, ss[i].uid4, 4);
                    has_target_uid4 = 1;
                }
            }
            sv_export_free(ss, ns);
        }
    }

    if (!has_target_uid4 && !ps4) {
        uint32_t uv = (uint32_t)strtoul(uid, NULL, 16);
        memcpy(target_uid4, &uv, 4);
        has_target_uid4 = 1;
    }
    int ok = 1;
    for (int i = 0; i < nslots && ok; i++) {
        sv_slot_export_t *slot = &slots[i];
        const char *image = NULL;
        for (int k = 0; k < ncurrent; k++)
            if (!strcmp(current[k].name, slot->name))
                image = current[k].image;
        sv_phase("Saves: restaurando %s, slot %s (%d de %d)...",
                 title_id, slot->name, i + 1, nslots);
        // Re-assina o param.sfo extraido se a conta difere.
        const char *patched_rel = NULL;
        if ((has_target_aid && slot->has_aid &&
             memcmp(slot->aid, target_aid, 8)) ||
            (!ps4 && has_target_uid4 && slot->has_uid4 &&
             memcmp(slot->uid4, target_uid4, 4))) {
            for (int j = 0; j < slot->count; j++) {
                if (strcasecmp(slot->files[j].rel, "param.sfo") &&
                    strcasecmp(slot->files[j].rel, "sce_sys/param.sfo"))
                    continue;
                FILE *f = fopen(slot->files[j].disk, "r+b");
                if (!f) { ok = 0; break; }
                uint8_t buf[65536];
                size_t n = fread(buf, 1, sizeof(buf), f);
                int done = sv_sfo_resign(buf, n, ps4, target_aid,
                                         has_target_uid4 ? target_uid4
                                                         : NULL);
                int wok = done && fseek(f, 0, SEEK_SET) == 0 &&
                          fwrite(buf, 1, n, f) == n;
                if (fclose(f) != 0) wok = 0;
                if (!wok) { ok = 0; break; }
                patched_rel = slot->files[j].rel;
                sv_log("restore %s slot %s: param.sfo re-assinado "
                       "(aid%s)", title_id, slot->name,
                       done & 2 ? "+uid" : "");
                break;
            }
            if (!ok) {
                snprintf(err, err_cap,
                         "não foi possível re-assinar o param.sfo do slot "
                         "%s. Nada foi alterado.", slot->name);
                break;
            }
        }
        if (!image) {
            // Inalcancavel (nmissing barra antes); nunca criar do zero.
            snprintf(err, err_cap,
                     "Para restaurar seu Save, abra o jogo ao "
                     "menos uma vez. Nada foi alterado.");
            ok = 0;
            break;
        }
        sv_phase("Saves: fase montando o slot existente %s...",
                 slot->name);
        pthread_mutex_lock(&g_save_mtx);
        int mounted = save_mount_internal(image) == 0;
        int edited = 0, unmounted = 1;
        if (mounted) {
            sv_phase("Saves: fase gravando arquivos no slot %s...",
                     slot->name);
            edited = sv_prune_inner(SAVE_MNT, "", slot->files,
                                    slot->count) &&
                     sv_copy_in(slot->files, slot->count);
            sync();
            sv_phase("Saves: fase fechando/re-selando o slot %s...",
                     slot->name);
            // Falhou editando: discard joga a copia fora, original intacto.
            unmounted = save_umount_internal(edited ? 0 : 1) == 0;
        }
        pthread_mutex_unlock(&g_save_mtx);
        if (!mounted) {
            snprintf(err, err_cap,
                     "fase montando: não foi possível abrir o save "
                     "atual %s (%s). Nada foi alterado.",
                     slot->name, g_save_err);
            ok = 0;
            break;
        }
        if (!edited) {
            snprintf(err, err_cap,
                     "fase gravando arquivos: falha ao gravar no slot "
                     "%s (save maior que o slot?). O original foi "
                     "mantido.", slot->name);
            ok = 0;
            break;
        }
        if (!unmounted) {
            snprintf(err, err_cap,
                     "fase fechando/re-selando: o slot %s não fechou "
                     "direito; reinicie o console e confira o jogo. "
                     "Backup de segurança: %s",
                     slot->name, safety_name);
            ok = 0;
            break;
        }
        // Verificacao: reabre e confere os hashes internos. O
        // PS5PARAM do slot existente nao e tocado (continua valido).
        sv_phase("Saves: fase verificando o slot %s...", slot->name);
        pthread_mutex_lock(&g_save_mtx);
        int remounted = save_mount_internal(image) == 0;
        int verified = remounted &&
                       sv_verify_inner(slot->files, slot->count,
                                       patched_rel);
        if (remounted) save_umount_internal(1);
        pthread_mutex_unlock(&g_save_mtx);
        if (!verified) {
            snprintf(err, err_cap,
                     "fase verificando: o slot %s foi gravado mas não "
                     "conferiu na releitura. Backup de segurança: %s",
                     slot->name, safety_name);
            ok = 0;
            break;
        }
        sv_log("restore %s uid=%s slot=%s ok (safety=%s)",
               title_id, uid, slot->name, safety_name);
    }
    free(current);
    sv_export_free(slots, nslots);
    sv_rmtree(SV_WORK);
    if (ok) {
        char line[640];
        snprintf(line, sizeof(line),
                 "Saves: %s restaurado. Backup de segurança do "
                 "estado anterior: %s", title_id, safety_name);
        sv_set_line(line);
    }
    return ok;
}

// ---------- job em segundo plano ----------

static void *sv_job_thread(void *arg) {
    sv_job_t *job = (sv_job_t *)arg;
    __sync_fetch_and_add(&g_busy, 1);
    sv_log("job iniciado: %s uid=%s title=%s ps4=%d",
           job->delete_only ? "apagar"
                            : job->restore_zip[0] ? "restaurar" : "backup",
           job->uid, job->title_id, job->ps4);
    char err[640] = "";
    if (job->delete_only) {
        int ds = 0;
        if (!sv_delete_backup(job->restore_zip, &ds, err, sizeof(err))) {
            char line[900];
            snprintf(line, sizeof(line),
                     "Saves: não apagou %s: %s O backup continua no "
                     "console.", job->restore_zip, err);
            sv_set_line(line);
            sv_log("apagar falhou: %s", err);
        } else {
            char line[900];
            if (ds == 1)
                snprintf(line, sizeof(line),
                         "Saves: backup %s apagado do console e do "
                         "Google Drive.", job->restore_zip);
            else if (ds == -1)
                snprintf(line, sizeof(line),
                         "Saves: backup %s apagado do console. Sem conta "
                         "Google conectada, a cópia da nuvem (se houver) "
                         "não foi tocada.", job->restore_zip);
            else
                snprintf(line, sizeof(line),
                         "Saves: backup %s apagado do console; ele não "
                         "estava na pasta %s do Drive.",
                         job->restore_zip, SV_DRIVE_FOLDER);
            sv_set_line(line);
        }
    } else if (job->restore_zip[0]) {
        if (!sv_do_restore(job->uid, job->restore_zip, err, sizeof(err))) {
            char line[800];
            snprintf(line, sizeof(line), "Saves: %s", err);
            sv_set_line(line);
            sv_log("restore falhou: %s", err);
        }
    } else {
        char zip_name[256] = "";
        if (!sv_do_backup(job->uid, job->title_id, job->ps4, NULL, SV_WORK,
                          zip_name, sizeof(zip_name), err, sizeof(err))) {
            char line[800];
            snprintf(line, sizeof(line), "Saves: %s", err);
            sv_set_line(line);
            sv_log("backup falhou: %s", err);
        } else {
            char zip_path[PATH_MAX], uerr[512] = "";
            snprintf(zip_path, sizeof(zip_path), "%s/%s", SV_DIR, zip_name);
            int up = sv_drive_upload(zip_path, zip_name,
                                     uerr, sizeof(uerr));
            char line[800], when[16];
            time_t now = time(NULL);
            struct tm tmv;
            localtime_r(&now, &tmv);
            strftime(when, sizeof(when), "%H:%M", &tmv);
            if (up == 1) {
                snprintf(line, sizeof(line),
                         "Saves: backup de %s enviado ao Google Drive "
                         "(%s) · %s.", job->title_id, zip_name, when);
                if (job->prune_previous) {
                    int failed = 0;
                    int deleted = sv_prune_previous(job->uid,
                                      job->title_id, zip_name, &failed);
                    char extra[256];
                    if (deleted && !failed)
                        snprintf(extra, sizeof(extra),
                                 " %d backup(s) anterior(es) apagado(s) "
                                 "do console e do Drive; ficou só este "
                                 "(segurança mantida).", deleted);
                    else if (deleted)
                        snprintf(extra, sizeof(extra),
                                 " %d anterior(es) apagado(s), %d não "
                                 "deu para apagar (veja o registro).",
                                 deleted, failed);
                    else if (failed)
                        snprintf(extra, sizeof(extra),
                                 " Não deu para apagar os anteriores "
                                 "(veja o registro); nada foi perdido.");
                    else
                        snprintf(extra, sizeof(extra),
                                 " Nenhum backup anterior para apagar.");
                    strncat(line, extra, sizeof(line) - strlen(line) - 1);
                }
            }
            else if (up == -1)
                snprintf(line, sizeof(line),
                         "Saves: backup de %s guardado no console (%s). "
                         "Conecte o Google na aba Nuvem para enviar · %s.%s",
                         job->title_id, zip_name, when,
                         job->prune_previous
                             ? " Os anteriores foram mantidos (só apago "
                               "depois de enviar)." : "");
            else
                snprintf(line, sizeof(line),
                         "Saves: backup de %s guardado no console (%s), "
                         "mas o envio falhou: %s", job->title_id, zip_name,
                         uerr);
            if (g_sv_last_param_warn) {
                const char *warn =
                    " Para restaurar seu Save, abra o jogo ao "
                    "menos uma vez.";
                strncat(line, warn, sizeof(line) - strlen(line) - 1);
            }
            sv_set_line(line);
        }
    }
    sv_log("job terminado em %ld s",
           g_sv_since ? (long)time(NULL) - g_sv_since : 0);
    __sync_fetch_and_sub(&g_busy, 1);
    g_sv_running = 0;
    g_sv_since = 0;
    free(job);
    return NULL;
}

// 1 = iniciou; 0 = ja rodando.
static int sv_job_start(const sv_job_t *job_in) {
    if (g_sv_running) return 0;
    sv_job_t *job = malloc(sizeof(*job));
    if (!job) return 0;
    *job = *job_in;
    g_sv_since = (long)time(NULL);
    g_sv_running = 1;
    sv_set_line(job->delete_only ? "Saves: apagando backup..."
                : job->restore_zip[0] ? "Saves: restaurando..."
                                      : "Saves: fazendo backup...");
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&a, 4 * 1024 * 1024);
    if (pthread_create(&t, &a, sv_job_thread, job) != 0) {
        g_sv_running = 0;
        free(job);
        sv_set_line("Saves: não conseguiu iniciar.");
        return 0;
    }
    pthread_attr_destroy(&a);
    return 1;
}


// ---------- backup automatico de saves na ativacao (v1.2.5) ----------
// Como os trofeus: hash dos arquivos internos de cada jogo/perfil;
// so zipa/envia o que mudou. Estado proprio, separado dos trofeus:
// cloud/save_auto_state.txt (uid|title|ps4|hash|zip|enviado).
// Nunca apaga nada; jogo em execucao e pulado; roda depois do
// backup automatico de trofeus, com status/contagens proprios.

#define SV_AUTO_STATE TM_ROOT "/cloud/save_auto_state.txt"

typedef struct {
    char uid[9], title_id[10], zip[256];
    int ps4, uploaded;
    uint64_t hash;
} sv_auto_entry_t;
static sv_auto_entry_t *g_sv_auto_entries = NULL;
static int g_sv_auto_count = 0, g_sv_auto_cap = 0;
static volatile int g_sv_auto_started = 0;

static sv_auto_entry_t *sv_auto_find(const char *uid,
                                     const char *title_id, int ps4) {
    for (int i = 0; i < g_sv_auto_count; i++) {
        sv_auto_entry_t *e = &g_sv_auto_entries[i];
        if (e->ps4 == ps4 && !strcmp(e->uid, uid) &&
            !strcmp(e->title_id, title_id)) return e;
    }
    return NULL;
}
static void sv_auto_record(const char *uid, const char *title_id,
                           int ps4, uint64_t hash, const char *zip,
                           int uploaded) {
    sv_auto_entry_t *e = sv_auto_find(uid, title_id, ps4);
    if (!e) {
        if (g_sv_auto_count == g_sv_auto_cap) {
            int cap = g_sv_auto_cap ? g_sv_auto_cap * 2 : 64;
            sv_auto_entry_t *arr = realloc(g_sv_auto_entries,
                                           cap * sizeof(*arr));
            if (!arr) return;
            g_sv_auto_entries = arr;
            g_sv_auto_cap = cap;
        }
        e = &g_sv_auto_entries[g_sv_auto_count++];
        snprintf(e->uid, sizeof(e->uid), "%s", uid);
        snprintf(e->title_id, sizeof(e->title_id), "%s", title_id);
        e->ps4 = ps4;
    }
    e->hash = hash;
    snprintf(e->zip, sizeof(e->zip), "%s", zip ? zip : "");
    e->uploaded = uploaded;
}
static void sv_auto_load_state(void) {
    FILE *f = fopen(SV_AUTO_STATE, "r");
    if (!f) return;
    char line[640], uid[16], title[16], zip[256];
    int ps4, uploaded;
    unsigned long long hash;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%15[^|]|%15[^|]|%d|%llx|%255[^|]|%d",
                   uid, title, &ps4, &hash, zip, &uploaded) == 6 &&
            sv_uid_ok(uid) && sv_title_ok(title) && sv_zip_name_ok(zip))
            sv_auto_record(uid, title, ps4, (uint64_t)hash, zip,
                           uploaded ? 1 : 0);
    }
    fclose(f);
}
static void sv_auto_save_state(void) {
    mkdir(TM_ROOT, 0755);
    mkdir(TM_ROOT "/cloud", 0700);
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof(tmp), SV_AUTO_STATE ".tmp");
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    for (int i = 0; i < g_sv_auto_count; i++) {
        sv_auto_entry_t *e = &g_sv_auto_entries[i];
        fprintf(f, "%s|%s|%d|%llx|%s|%d\n", e->uid, e->title_id,
                e->ps4, (unsigned long long)e->hash, e->zip,
                e->uploaded);
    }
    if (fclose(f) == 0) rename(tmp, SV_AUTO_STATE);
    else unlink(tmp);
}

// Zip local existente (manual ou automatico) com este mesmo hash:
// primeira ativacao nao duplica o que ja foi backupado a mao.
static int sv_auto_existing_zip(const char *uid, const char *title_id,
                                uint64_t hash, char *zip_out,
                                size_t zip_cap) {
    char want[32];
    snprintf(want, sizeof(want), "%016llx", (unsigned long long)hash);
    DIR *d = opendir(SV_DIR);
    struct dirent *e;
    int found = 0;
    while (d && !found && (e = readdir(d))) {
        if (sv_backup_is_safety(e->d_name)) continue;
        if (!sv_backup_local_matches(e->d_name, title_id, uid)) continue;
        char got[32] = "";
        if (sv_backup_local_meta(e->d_name, NULL, 0, NULL, 0,
                                 NULL, 0, got, sizeof(got)) &&
            !strcmp(got, want)) {
            snprintf(zip_out, zip_cap, "%s", e->d_name);
            found = 1;
        }
    }
    if (d) closedir(d);
    return found;
}

typedef struct { char uid[9], title_id[10]; int ps4; } sv_auto_game_t;
static int sv_auto_enumerate(sv_auto_game_t **out) {
    *out = NULL;
    int count = 0, cap = 0;
    DIR *home = opendir("/user/home");
    struct dirent *pe;
    while (home && (pe = readdir(home))) {
        if (!sv_uid_ok(pe->d_name)) continue;
        for (int ps4 = 0; ps4 <= 1; ps4++) {
            char base[PATH_MAX];
            snprintf(base, sizeof(base), "/user/home/%s/%s",
                     pe->d_name, ps4 ? "savedata" : "savedata_prospero");
            DIR *gd = opendir(base);
            struct dirent *ge;
            while (gd && (ge = readdir(gd))) {
                if (!sv_title_ok(ge->d_name)) continue;
                sv_slot_t *slots = NULL;
                int n = sv_list_slots(pe->d_name, ge->d_name, ps4,
                                      &slots);
                free(slots);
                if (n <= 0) continue;
                if (count == cap) {
                    int c = cap ? cap * 2 : 64;
                    sv_auto_game_t *arr = realloc(*out,
                                                  c * sizeof(*arr));
                    if (!arr) { closedir(gd); closedir(home); return count; }
                    *out = arr;
                    cap = c;
                }
                snprintf((*out)[count].uid, 9, "%s", pe->d_name);
                snprintf((*out)[count].title_id, 10, "%s", ge->d_name);
                (*out)[count].ps4 = ps4;
                count++;
            }
            if (gd) closedir(gd);
        }
    }
    if (home) closedir(home);
    return count;
}

static void *sv_auto_thread(void *arg) {
    (void)arg;
    sleep(2);   // painel e notificacao primeiro
    sv_set_line("Saves: backup automático aguardando os troféus...");
    for (int w = 0; w < 1800 && !g_cloud_auto_done; w++) sleep(1);
    while (g_sv_running) sleep(2);   // nao atropela operacao manual
    __sync_fetch_and_add(&g_busy, 1);
    g_sv_since = (long)time(NULL);
    g_sv_running = 1;
    sv_phase("Saves: verificando\xe2\x80\xa6");
    sv_auto_load_state();
    sv_auto_game_t *games = NULL;
    int total = sv_auto_enumerate(&games);
    int checked = 0, created = 0, unchanged = 0, skipped = 0;
    int sent = 0, send_failed = 0, no_account = 0;
    sv_mkdirs(SV_DIR);
    for (int i = 0; i < total; i++) {
        const char *uid = games[i].uid, *title = games[i].title_id;
        int ps4 = games[i].ps4;
        char game[256];
        sv_game_name(title, game, sizeof(game));
        checked++;
        sv_phase("Saves: backup automático: verificando %s "
                 "(%d de %d)...", game, i + 1, total);
        if (find_running_game_app(title)) {
            skipped++;
            sv_log("auto: pulado %s uid=%s (em execucao)", title, uid);
            continue;
        }
        char work[PATH_MAX];
        snprintf(work, sizeof(work), "%s/auto-export", SV_WORK);
        sv_rmtree(work);
        sv_mkdirs(work);
        char err[512] = "";
        sv_slot_export_t *slots = NULL;
        int nslots = sv_export_game(uid, title, ps4, work, &slots,
                                    err, sizeof(err));
        if (nslots < 0) {
            skipped++;
            sv_log("auto: pulado %s uid=%s: %s", title, uid, err);
            sv_rmtree(work);
            continue;
        }
        uint64_t hash = sv_overall_hash(slots, nslots);
        sv_auto_entry_t *entry = sv_auto_find(uid, title, ps4);
        char zip_name[256] = "";
        int have_zip = 0, is_new = 0;
        if (entry && entry->hash == hash && entry->zip[0]) {
            char zp[PATH_MAX];
            snprintf(zp, sizeof(zp), "%s/%s", SV_DIR, entry->zip);
            if (file_exists(zp)) {
                snprintf(zip_name, sizeof(zip_name), "%s", entry->zip);
                have_zip = 1;
            }
        }
        if (!have_zip &&
            sv_auto_existing_zip(uid, title, hash,
                                 zip_name, sizeof(zip_name)))
            have_zip = 1;
        if (have_zip) {
            unchanged++;
            int uploaded = entry && entry->hash == hash &&
                           !strcmp(entry->zip, zip_name)
                               ? entry->uploaded : 0;
            sv_auto_record(uid, title, ps4, hash, zip_name, uploaded);
        } else {
            if (sv_zip_exported(uid, title, game, ps4, slots, nslots,
                                NULL, zip_name, sizeof(zip_name),
                                NULL, err, sizeof(err))) {
                created++;
                is_new = 1;
                have_zip = 1;
                sv_auto_record(uid, title, ps4, hash, zip_name, 0);
            } else {
                skipped++;
                sv_log("auto: nao zipou %s uid=%s: %s", title, uid, err);
            }
        }
        sv_export_free(slots, nslots);
        sv_rmtree(work);
        // Envia o novo e tambem o pendente de rodada anterior
        // (sem conta/falha): o Drive deduplica pelo nome+tamanho.
        entry = sv_auto_find(uid, title, ps4);
        if (have_zip && entry && !entry->uploaded && !no_account) {
            char zp[PATH_MAX], uerr[512] = "";
            snprintf(zp, sizeof(zp), "%s/%s", SV_DIR, zip_name);
sv_phase("Saves: enviando %s (%d de %d)\xe2\x80\xa6", game, i + 1, total);
            int up = sv_drive_upload(zp, zip_name, uerr, sizeof(uerr));
            if (up == 1) {
                sent++;
                entry->uploaded = 1;
            } else if (up == -1) {
                no_account = 1;
            } else {
                send_failed++;
                sv_log("auto: envio falhou %s: %s", zip_name, uerr);
            }
        }
        (void)is_new;
        sv_auto_save_state();   // a cada jogo: queda nao perde o mapa
sv_phase("Saves: verificando %d de %d\xe2\x80\xa6", checked, total);
    }
    free(games);
    sv_auto_save_state();
    char when[16], line[900];
    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    strftime(when, sizeof(when), "%H:%M", &tmv);
    // Linha curta (Fernando: sem detalhes).
    char extra[160] = "";
    if (send_failed > 0)
        snprintf(extra, sizeof(extra), " \xc2\xb7 %d %s", send_failed,
                 send_failed == 1 ? "falhou" : "falharam");
    else if (no_account && sent == 0 && created > 0)
        snprintf(extra, sizeof(extra), " \xc2\xb7 sem conta Google");
    else if (sent > 0)
        snprintf(extra, sizeof(extra), " \xc2\xb7 %d %s", sent,
                 sent == 1 ? "enviado" : "enviados");
    if (checked == 0)
        snprintf(line, sizeof(line), "Saves: nenhum jogo%s \xc2\xb7 %s",
                 extra, when);
    else if (created == 0)
        snprintf(line, sizeof(line),
                 "Saves: %d %s \xc2\xb7 sem mudan\xc3\xa7" "a%s \xc2\xb7 %s",
                 checked, checked == 1 ? "jogo" : "jogos", extra, when);
    else
        snprintf(line, sizeof(line),
                 "Saves: %d %s \xc2\xb7 %d %s%s \xc2\xb7 %s",
                 checked, checked == 1 ? "jogo" : "jogos",
                 created, created == 1 ? "novo" : "novos", extra, when);
    sv_set_line(line);
    sv_log("auto: done checked=%d created=%d unchanged=%d "
           "skipped=%d sent=%d send_failed=%d no_account=%d",
           checked, created, unchanged, skipped, sent,
           send_failed, no_account);
    g_sv_running = 0;
    g_sv_since = 0;
    __sync_fetch_and_sub(&g_busy, 1);
    return NULL;
}

static void sv_auto_start(void) {
    if (g_sv_auto_started) return;
    g_sv_auto_started = 1;
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&a, 4 * 1024 * 1024);
    if (pthread_create(&t, &a, sv_auto_thread, NULL) != 0)
        sv_set_line("Saves: backup automático não conseguiu iniciar.");
    pthread_attr_destroy(&a);
}

// ---------- lista para o painel (JSON) ----------
// {line, running, profiles:[{uid,name,games:[{title_id,game,ps4,
//   running,total_size,slots:[{name,size,mtime}]}]}],
//  backups:[{file,title_id,game,uid,size,mtime,safety}]}
static size_t sv_list_json(uint8_t *b, size_t cap) {
    size_t o = 0;
    char line[640], eline[1000];
    sv_line(line, sizeof(line));
    cloud_json_escape_into(eline, sizeof(eline), line);
#define SVJ(...) do { if (o + 2048 < cap) \
        o += (size_t)snprintf((char *)b + o, cap - o, __VA_ARGS__); } while (0)
#define SVS(s) do { char esc_[800]; \
        cloud_json_escape_into(esc_, sizeof(esc_), (s)); \
        SVJ("\"%s\"", esc_); } while (0)
    SVJ("{\"line\":\"%s\",\"running\":%s,\"profiles\":[",
        eline, sv_running() ? "true" : "false");
    DIR *home = opendir("/user/home");
    struct dirent *pe;
    int first_profile = 1;
    while (home && (pe = readdir(home))) {
        if (!sv_uid_ok(pe->d_name)) continue;
        char uid[9], uname[128];
        snprintf(uid, sizeof(uid), "%s", pe->d_name);
        sv_username(uid, uname, sizeof(uname));
        SVJ("%s{\"uid\":\"%s\",\"name\":", first_profile ? "" : ",", uid);
        SVS(uname);
        SVJ(",\"games\":[");
        first_profile = 0;
        int first_game = 1;
        for (int ps4 = 0; ps4 <= 1; ps4++) {
            char base[PATH_MAX];
            snprintf(base, sizeof(base), "/user/home/%s/%s", uid,
                     ps4 ? "savedata" : "savedata_prospero");
            DIR *gd = opendir(base);
            struct dirent *ge;
            while (gd && (ge = readdir(gd))) {
                if (!sv_title_ok(ge->d_name)) continue;
                sv_slot_t *slots = NULL;
                int n = sv_list_slots(uid, ge->d_name, ps4, &slots);
                if (n <= 0) { free(slots); continue; }
                char game[256];
                sv_game_name(ge->d_name, game, sizeof(game));
                unsigned long long total = 0;
                for (int i = 0; i < n; i++) total += slots[i].size;
                SVJ("%s{\"title_id\":\"%s\",\"game\":",
                    first_game ? "" : ",", ge->d_name);
                SVS(game);
                SVJ(",\"ps4\":%s,\"running\":%s,\"total_size\":%llu,"
                    "\"slots\":[",
                    ps4 ? "true" : "false",
                    find_running_game_app(ge->d_name) ? "true" : "false",
                    total);
                first_game = 0;
                for (int i = 0; i < n; i++)
                    SVJ("%s{\"name\":\"%s\",\"size\":%llu,\"mtime\":%ld}",
                        i ? "," : "", slots[i].name, slots[i].size,
                        slots[i].mtime);
                SVJ("]}");
                free(slots);
            }
            if (gd) closedir(gd);
        }
        SVJ("]}");
    }
    if (home) closedir(home);
    SVJ("],\"backups\":[");
    DIR *bd = opendir(SV_DIR);
    struct dirent *be;
    int first_backup = 1;
    while (bd && (be = readdir(bd))) {
        size_t l = strlen(be->d_name);
        if (l < 5 || strcmp(be->d_name + l - 4, ".zip")) continue;
        if (!sv_zip_name_ok(be->d_name)) continue;
        char p[PATH_MAX];
        snprintf(p, sizeof(p), "%s/%s", SV_DIR, be->d_name);
        struct stat st;
        if (stat(p, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        char title_id[16] = "", buid[16] = "", bgame[256] = "";
        sv_backup_local_meta(be->d_name, title_id, sizeof(title_id),
                             buid, sizeof(buid), bgame, sizeof(bgame),
                             NULL, 0);
        if (!title_id[0]) {
            char code[16]; int is_save = 0;
            if (backup_parse_new_name(be->d_name, code, sizeof(code),
                                      &is_save, NULL) && is_save)
                snprintf(title_id, sizeof(title_id), "%s", code);
        }
        if (!bgame[0]) sv_game_name(title_id, bgame, sizeof(bgame));
        SVJ("%s{\"file\":", first_backup ? "" : ",");
        SVS(be->d_name);
        SVJ(",\"title_id\":\"%s\",\"game\":", title_id);
        SVS(bgame);
        SVJ(",\"uid\":\"%s\",\"size\":%lld,\"mtime\":%ld,"
            "\"safety\":%s}", buid,
            (long long)st.st_size, (long)st.st_mtime,
            sv_backup_is_safety(be->d_name) ? "true" : "false");
        first_backup = 0;
    }
    if (bd) closedir(bd);
    SVJ("]}");
#undef SVJ
#undef SVS
    return o;
}

#endif // SAVE_HOST_TEST
#endif // SAVE_BACKUP_H
