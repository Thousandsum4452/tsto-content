// See wants.h. The XML is read by looking for the few elements needed.
#include "wants.h"
#include "script.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

const char *const g_lang_codes[LANG_COUNT] = {"en", "fr", "it", "de", "es", "ko", "zh", "cn", "pt",
                                              "ru", "tc", "da", "sv", "no", "nl", "tr", "th"};
const char *const g_lang_names[LANG_COUNT] = {"English", "French", "Italian", "German", "Spanish", "Korean",
                                              "Chinese (zh)", "Chinese (cn)", "Portuguese", "Russian",
                                              "Chinese (traditional)", "Danish", "Swedish", "Norwegian", "Dutch",
                                              "Turkish", "Thai"};

void packages_free(PackageList *l) {
    free(l->p);
    free(l->slots);
    memset(l, 0, sizeof *l);
}

static uint32_t hash_of(const char *s) {
    uint32_t h = 2166136261u;
    for (; *s; s++) h = (h ^ (unsigned char)*s) * 16777619u;
    return h;
}

static void rehash(PackageList *l, int nslots) {
    free(l->slots);
    l->slots = calloc((size_t)nslots, sizeof *l->slots);
    l->nslots = nslots;
    for (int i = 0; i < l->n; i++) {
        uint32_t h = hash_of(l->p[i].rel) & (uint32_t)(nslots - 1);
        while (l->slots[h]) h = (h + 1) & (uint32_t)(nslots - 1);
        l->slots[h] = (uint32_t)i + 1;
    }
}

void packages_add(PackageList *l, const char *rel, uint32_t kb) {
    if (!l->nslots || (l->n + 1) * 2 > l->nslots) rehash(l, l->nslots ? l->nslots * 2 : 4096);
    uint32_t h = hash_of(rel) & (uint32_t)(l->nslots - 1);
    while (l->slots[h]) {
        if (!strcmp(l->p[l->slots[h] - 1].rel, rel)) return;                    // listed already
        h = (h + 1) & (uint32_t)(l->nslots - 1);
    }
    if (l->n == l->cap) {
        int cap = l->cap ? l->cap * 2 : 2048;
        Package *p = realloc(l->p, (size_t)cap * sizeof *p);
        if (!p) return;
        l->p = p;
        l->cap = cap;
    }
    snprintf(l->p[l->n].rel, sizeof l->p[0].rel, "%s", rel);
    l->p[l->n].kb = kb;
    l->slots[h] = (uint32_t)++l->n;
}

// The value of attribute name inside [tag, end) (name="value"); "" if absent
static void attr(const char *tag, const char *end, const char *name, char *out, size_t n) {
    out[0] = 0;
    size_t nl = strlen(name);
    for (const char *p = tag; p && p < end; p++) {
        p = strstr(p, name);
        if (!p || p >= end) return;
        if ((p == tag || p[-1] == ' ' || p[-1] == '\t' || p[-1] == '\n' || p[-1] == '\r') && p[nl] == '=' && (p[nl + 1] == '"' || p[nl + 1] == '\'')) {
            char q = p[nl + 1];
            const char *v = p + nl + 2, *e = v;
            while (e < end && *e != q) e++;
            size_t len = (size_t)(e - v) < n - 1 ? (size_t)(e - v) : n - 1;
            memcpy(out, v, len);
            out[len] = 0;
            return;
        }
    }
}

// The val="" of the first <element .../> inside [from, end)
static void child_val(const char *from, const char *end, const char *element, char *out, size_t n) {
    out[0] = 0;
    char open[48];
    snprintf(open, sizeof open, "<%s", element);
    const char *p = strstr(from, open);
    if (!p || p >= end) return;
    const char *close = strchr(p, '>');
    if (!close || close > end) return;
    attr(p, close, "val", out, n);
}

int index_list_indexes(const char *xml, char (*out)[176], int max) {
    int n = 0;
    for (const char *p = xml; (p = strstr(p, "<IndexFile")) && n < max; p++) {
        const char *end = strchr(p, '>');
        if (!end) break;
        char v[176];
        attr(p, end, "index", v, sizeof v);
        if (!v[0]) continue;
        for (char *c = v; *c; c++) if (*c == ':') *c = '/';
        if (strncmp(v, "dlc/", 4)) {                       // "dlc:X.zip" is usual; a bare name lives in dlc/ too
            char t[176];
            snprintf(t, sizeof t, "dlc/%s", v);
            snprintf(v, sizeof v, "%s", t);
        }
        if (strstr(v, "..")) continue;
        snprintf(out[n++], 176, "%s", v);
    }
    return n;
}

bool index_wanted(const char *rel, const Choice *c) {
    return c->mode != LITE || strstr(rel, "v4_69") != NULL;
}

static void version_of(const char *s, int v[3]) {
    v[0] = v[1] = v[2] = 0;
    for (int i = 0; i < 3 && *s; i++) {
        while (*s && (*s < '0' || *s > '9')) s++;
        if (!*s) break;
        v[i] = (int)strtol(s, (char **)&s, 10);
    }
}

static const char *const g_base_tiers[] = {"all", "iphone", "25", "wav"};
static const char *const g_all_tiers[] = {"25", "50", "100", "retina", "iphone", "ipad", "ipad3", "mp3", "caf", "wav"};

bool index_base_tier(const char *tier) {
    for (size_t i = 0; i < sizeof g_base_tiers / sizeof g_base_tiers[0]; i++) if (!strcasecmp(tier, g_base_tiers[i])) return true;
    return false;
}

static bool in_list(const char *list, const char *word) {
    size_t w = strlen(word);
    for (const char *p = list; p && *p;) {
        const char *e = strchr(p, ',');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == w && !strncasecmp(p, word, w)) return true;
        p = e ? e + 1 : NULL;
    }
    return false;
}

bool index_tier_of(const char *file_name, char *tier, size_t n) {
    const char *base = strrchr(file_name, '/');
    base = base ? base + 1 : file_name;
    // the part before "-r<digits>-": NAME-TIER or NAME-TIER-LANG
    const char *r = NULL;
    for (const char *p = base; (p = strstr(p, "-r")); p++)
        if (p[2] >= '0' && p[2] <= '9') r = p;
    if (!r) return false;
    char head[200];
    snprintf(head, sizeof head, "%.*s", (int)(r - base), base);
    for (int k = 0; k < 2; k++) {                    // the last two parts
        char *dash = strrchr(head, '-');
        if (!dash) return false;
        for (size_t i = 0; i < sizeof g_all_tiers / sizeof g_all_tiers[0]; i++)
            if (!strcasecmp(dash + 1, g_all_tiers[i])) { snprintf(tier, n, "%s", g_all_tiers[i]); return true; }
        *dash = 0;
    }
    return false;
}

bool index_lite_wants(const char *platform, const char *tier, const char *min_version, const char *extra) {
    if (strcasecmp(platform, "all") && strcasecmp(platform, "android")) return false;
    if (!index_base_tier(tier) && !in_list(extra, tier)) return false;
    int v[3];
    version_of(min_version, v);
    static const int game[3] = {4, 69, 5};
    for (int i = 0; i < 3; i++) {
        if (v[i] < game[i]) return true;
        if (v[i] > game[i]) return false;
    }
    return true;
}

static bool lang_wanted(const char *lang, const Choice *c) {
    if (c->mode == AS_SCRIPT) return !lang[0] || !c->script_languages[0] || script_lists(c->script_languages, lang);
    if (!lang[0] || !strcasecmp(lang, "all") || c->all_languages) return true;
    for (int i = 0; i < LANG_COUNT; i++) if (c->lang[i] && !strcasecmp(lang, g_lang_codes[i])) return true;
    return false;
}

int index_add_packages(const char *xml, size_t len, const Choice *c, PackageList *l) {
    int count = 0;
    const char *xml_end = xml + len;
    for (const char *p = xml; (p = strstr(p, "<Package")) && p < xml_end; p++) {
        if (p[8] != ' ' && p[8] != '>' && p[8] != '\t' && p[8] != '\n' && p[8] != '\r') continue;   // not <PackageX
        const char *tag_end = strchr(p, '>');
        if (!tag_end) break;
        const char *body_end = strstr(tag_end, "</Package>");
        if (!body_end) body_end = xml_end;
        count++;
        char platform[24], tier[24], minv[24], file[200], lang[24], size[24];
        attr(p, tag_end, "platform", platform, sizeof platform);
        attr(p, tag_end, "tier", tier, sizeof tier);
        attr(p, tag_end, "minVersion", minv, sizeof minv);
        child_val(tag_end, body_end, "FileName", file, sizeof file);
        child_val(tag_end, body_end, "Language", lang, sizeof lang);
        child_val(tag_end, body_end, "FileSize", size, sizeof size);
        p = body_end;
        if (!file[0]) continue;
        if (!lang_wanted(lang, c)) continue;
        if (c->mode == AS_SCRIPT && c->script_tiers[0] && !script_lists(c->script_tiers, tier)) continue;
        if (c->mode == LITE && !index_lite_wants(platform, tier, minv, c->extra_tiers)) continue;
        for (char *ch = file; *ch; ch++) if (*ch == ':') *ch = '/';
        if (strstr(file, "..") || file[0] == '/') continue;
        packages_add(l, file, (uint32_t)strtoul(size, NULL, 10));
    }
    return count;
}
