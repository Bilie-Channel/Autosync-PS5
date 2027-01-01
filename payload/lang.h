#ifndef AUTOSYNC_LANG_H
#define AUTOSYNC_LANG_H
// Autosync PS5 v1.6.2 — idioma sempre do console (arabe RTL na GUI).
// sceSystemServiceParamGetInt(1) = idioma do sistema (ABI PS4/PS5,
// ids 0..30). GUI traduzida: pt/es/en; outros idiomas do console
// caem para ingles na GUI, mas nomes de jogos usam a tag exata.
#include <stdio.h>
#include <string.h>
extern int sceSystemServiceParamGetInt(int param_id, int *value);
static const char *const g_console_lang_tags[] = {
    "ja-JP","en-US","fr-FR","es-ES","de-DE","it-IT","nl-NL","pt-PT",
    "ru-RU","ko-KR","zh-Hant","zh-Hans","fi-FI","sv-SE","da-DK","no-NO",
    "pl-PL","pt-BR","en-GB","tr-TR","es-419","ar-SA","fr-CA","cs-CZ",
    "hu-HU","el-GR","ro-RO","th-TH","vi-VN","id-ID","uk-UA"
};
static int console_lang_id(void) {
    static int cached = -2;
    if (cached == -2) {
        int v = -1;
        cached = (sceSystemServiceParamGetInt(1, &v) == 0 &&
                  v >= 0 && v < (int)(sizeof(g_console_lang_tags) /
                                      sizeof(*g_console_lang_tags)))
                     ? v : -1;
    }
    return cached;
}
static const char *console_lang_tag(void) {
    int id = console_lang_id();
    return id >= 0 ? g_console_lang_tags[id] : "en-US";
}
// Escolha nas Configuracoes: /data/trophy_manager/language.txt
// ("auto" ou pt/pt-BR/en/es/fr/de/it/ja/ar). Padrao: auto (console).
static void lang_choice(char *out, size_t cap) {
    snprintf(out, cap, "auto");
    FILE *f = fopen("/data/trophy_manager/language.txt", "r");
    if (!f) return;
    char buf[16] = "";
    if (fgets(buf, sizeof(buf), f)) {
        buf[strcspn(buf, "\r\n ")] = '\0';
        const char *ok[] = {"auto","pt","pt-BR","en","es","fr","de","it","ja","ar",NULL};
        for (int i = 0; ok[i]; i++)
            if (!strcmp(buf, ok[i])) snprintf(out, cap, "%s", buf);
    }
    fclose(f);
}
static const char *effective_lang_tag(void) {
    static char tag[16];
    char choice[16]; lang_choice(choice, sizeof(choice));
    const char *t = !strcmp(choice, "pt") ? "pt-PT" :
                    !strcmp(choice, "pt-BR") ? "pt-BR" :
                    !strcmp(choice, "en") ? "en-US" :
                    !strcmp(choice, "es") ? "es-ES" :
                    !strcmp(choice, "fr") ? "fr-FR" :
                    !strcmp(choice, "de") ? "de-DE" :
                    !strcmp(choice, "it") ? "it-IT" :
                    !strcmp(choice, "ja") ? "ja-JP" :
                    !strcmp(choice, "ar") ? "ar-SA" : console_lang_tag();
    snprintf(tag, sizeof(tag), "%s", t);
    return tag;
}
// 0=pt 1=en 2=es 3=fr 4=de 5=it 6=ja 7=ar; outros -> en.
static int ui_lang(void) {
    const char *t = effective_lang_tag();
    if (t[0] == 'p' && t[1] == 't') return 0;
    if (t[0] == 'e' && t[1] == 's') return 2;
    if (t[0] == 'f' && t[1] == 'r') return 3;
    if (t[0] == 'd' && t[1] == 'e') return 4;
    if (t[0] == 'i' && t[1] == 't') return 5;
    if (t[0] == 'j' && t[1] == 'a') return 6;
    if (t[0] == 'a' && t[1] == 'r') return 7;
    return 1;
}
static const char *tr3(const char *pt, const char *en, const char *es) {
    int l = ui_lang();
    return l == 0 ? pt : l == 2 ? es : en;
}
static const char *tr4(const char *pt, const char *en, const char *es,
                       const char *ar) {
    return ui_lang() == 7 ? ar : tr3(pt, en, es);
}
static const char *kind_word_trophies(void) {
    switch (ui_lang()) {
    case 0: return "trof\xc3\xa9" "us";
    case 2: return "trofeos";
    case 3: return "troph\xc3\xa9" "es";
    case 4: return "Troph\xc3\xa4" "en";
    case 5: return "trofei";
    case 6: return "\xe3\x83\x88\xe3\x83\xad\xe3\x83\x95\xe3\x82\xa3\xe3\x83\xbc";
    case 7: return "جوائز";
    default: return "trophies";
    }
}
static const char *kind_word_save(void) {
    switch (ui_lang()) {
    case 2: return "guardado";
    case 3: return "sauvegarde";
    case 4: return "Speicherstand";
    case 5: return "salvataggio";
    case 6: return "\xe3\x82\xbb\xe3\x83\xbc\xe3\x83\x96";
    case 7: return "حفظ";
    default: return "save";
    }
}
static const char *kind_word_safety(void) {
    switch (ui_lang()) {
    case 0: return "seguran\xc3\xa7" "a";
    case 2: return "seguridad";
    case 3: return "s\xc3\xa9" "curit\xc3\xa9";
    case 4: return "Sicherheit";
    case 5: return "sicurezza";
    case 6: return "\xe5\xae\x89\xe5\x85\xa8";
    case 7: return "أمان";
    default: return "safety";
    }
}

#endif
