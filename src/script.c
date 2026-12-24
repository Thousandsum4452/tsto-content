// See script.h.
#include "script.h"
#include "log.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

// ---- the few things of Python that settings are made of ---------------------------------------------------------
enum { NAMES = 64, TEXT = 400 };
typedef enum { NOTHING, WORDS, TRUTH } Kind;         // WORDS: one text, or a list of them: ",a,b,"
typedef struct { char name[40]; Kind kind; bool list, yes; char text[TEXT]; } Value;
typedef struct { const char *p; int depth; Value names[NAMES]; int count; } Reader;

static void skip(Reader *r) {                        // blanks and comments; the end of a line only inside brackets
    for (;; r->p++) {
        if (*r->p == '#') while (*r->p && *r->p != '\n') r->p++;
        if (*r->p == '\\' && (r->p[1] == '\n' || (r->p[1] == '\r' && r->p[2] == '\n'))) { r->p += r->p[1] == '\r' ? 2 : 1; continue; }
        if (*r->p == ' ' || *r->p == '\t' || *r->p == '\r' || (*r->p == '\n' && r->depth)) continue;
        return;
    }
}

static const Value *known(const Reader *r, const char *name, size_t n) {
    for (int i = r->count - 1; i >= 0; i--) if (strlen(r->names[i].name) == n && !memcmp(r->names[i].name, name, n)) return &r->names[i];
    return NULL;
}

static bool add(char *to, size_t room, const char *what, size_t n) {
    const size_t at = strlen(to);
    if (at + n + 1 > room) return false;
    memcpy(to + at, what, n);
    to[at + n] = 0;
    return true;
}

static bool quoted(Reader *r, char *out, bool raw) {  // at the quote; adds the text to out
    const char q = *r->p;
    const bool three = r->p[1] == q && r->p[2] == q;
    r->p += three ? 3 : 1;
    for (;;) {
        char c = *r->p;
        if (!c || (!three && c == '\n')) return false;
        if (c == q && (!three || (r->p[1] == q && r->p[2] == q))) { r->p += three ? 3 : 1; return true; }
        if (c == '\\' && !raw) {
            c = *++r->p;
            if (!c) return false;
            if (c == 'n') c = '\n';
            else if (c == 't') c = '\t';
        }
        if (!add(out, TEXT, &c, 1)) return false;
        r->p++;
    }
}

static bool value(Reader *r, Value *v);
static bool one(Reader *r, Value *v) {                // without what may follow with +
    *v = (Value){ .kind = NOTHING };
    skip(r);
    if (*r->p == '[' || *r->p == '(' || *r->p == '{') {
        const char close = *r->p == '[' ? ']' : *r->p == '(' ? ')' : '}';
        bool comma = close != ')';
        v->kind = WORDS;
        strcpy(v->text, ",");
        r->p++;
        r->depth++;
        Value x = { .kind = NOTHING };
        int n = 0;
        for (skip(r); *r->p != close; skip(r)) {
            if (!value(r, &x)) return false;
            if (x.kind == WORDS && !x.list && (!add(v->text, TEXT, x.text, strlen(x.text)) || !add(v->text, TEXT, ",", 1))) return false;
            n++;
            skip(r);
            if (*r->p == ',') { comma = true; r->p++; }
            else if (*r->p != close) return false;
        }
        r->p++;
        r->depth--;
        if (!comma && n == 1) *v = x;                 // only brackets around one thing
        else v->list = true;
        return true;
    }
    bool raw = false, format = false;
    const char *begin = r->p;
    while (isalnum((unsigned char)*r->p) || *r->p == '_') r->p++;
    size_t n = (size_t)(r->p - begin);
    if (*r->p == '"' || *r->p == '\'') {              // with r, b, u or f in front, or nothing
        for (size_t i = 0; i < n; i++) { raw |= tolower((unsigned char)begin[i]) == 'r'; format |= tolower((unsigned char)begin[i]) == 'f'; }
        if (n > 2) return false;
        v->kind = WORDS;
        if (!quoted(r, v->text, raw)) return false;
        for (skip(r); *r->p == '"' || *r->p == '\''; skip(r)) if (!quoted(r, v->text, raw)) return false;     // "a" "b"
        if (!format) return true;
        char out[TEXT] = "";                          // f"http://{HOST}/": names only
        for (const char *p = v->text; *p; ) {
            const char *end = *p == '{' ? strchr(p, '}') : NULL;
            if (!end) { if (!add(out, sizeof out, p++, 1)) return false; continue; }
            const Value *x = known(r, p + 1, (size_t)(end - p - 1));
            if (!x || x->kind != WORDS || x->list || !add(out, sizeof out, x->text, strlen(x->text))) return false;
            p = end + 1;
        }
        strcpy(v->text, out);
        return true;
    }
    if (!n) return false;
    if (n == 4 && !memcmp(begin, "True", 4)) { v->kind = TRUTH; v->yes = true; return true; }
    if (n == 5 && !memcmp(begin, "False", 5)) { v->kind = TRUTH; return true; }
    if (isdigit((unsigned char)*begin)) return true;  // a number: nothing we need
    const Value *x = known(r, begin, n);
    if (!x || *r->p == '(' || *r->p == '.') return false;                    // a call, or a name we don't know
    char name[40];
    memcpy(name, v->name, sizeof name);
    *v = *x;
    memcpy(v->name, name, sizeof name);
    if (*r->p == '[') return false;
    return true;
}

static bool value(Reader *r, Value *v) {
    if (!one(r, v)) return false;
    for (skip(r); *r->p == '+'; skip(r)) {
        Value more;
        r->p++;
        if (!one(r, &more) || more.kind != WORDS || v->kind != WORDS || more.list != v->list) return false;
        if (!add(v->text, TEXT, more.text + v->list, strlen(more.text + v->list))) return false;
    }
    return true;
}

// Every NAME = value that begins a line
static void read_names(Reader *r, const char *text) {
    static const char bom[] = "\xef\xbb\xbf";
    if (!strncmp(text, bom, 3)) text += 3;
    for (const char *line = text; line && *line; line = strchr(line, '\n'), line = line ? line + 1 : NULL) {
        const char *p = line;
        while (isalnum((unsigned char)*p) || *p == '_') p++;
        const size_t n = (size_t)(p - line);
        if (!n || n >= sizeof r->names[0].name || isdigit((unsigned char)*line)) continue;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == ':' ) { while (*p && *p != '=' && *p != '\n') p++; }       // BASE_URL: str = "..."
        if (*p != '=' || p[1] == '=' || r->count == NAMES) continue;
        Value v;
        r->p = p + 1;
        r->depth = 0;
        if (!value(r, &v) || v.kind == NOTHING) continue;
        memcpy(v.name, line, n);
        v.name[n] = 0;
        r->names[r->count++] = v;
    }
}

// ---- what the app needs of it -----------------------------------------------------------------------------------
static bool has(const char *name, const char *word) {                        // in any letters
    const size_t n = strlen(word);
    for (; *name; name++) if (!strncasecmp(name, word, n)) return true;
    return false;
}

static bool is_address(const Value *v) { return v->kind == WORDS && !v->list && (!strncasecmp(v->text, "http://", 7) || !strncasecmp(v->text, "https://", 8)); }

static bool take_address(const char *text, Script *s, char *why, size_t n) {
    if (!strncasecmp(text, "https://", 8)) {
        snprintf(why, n, "Its address begins with https://. This app can only do http://.");
        return false;
    }
    const char *host = text + 7, *path = strchr(host, '/');
    if (!path) path = "/";
    size_t length = strcspn(host, "/");
    const char *colon = memchr(host, ':', length);
    s->port = colon ? atoi(colon + 1) : 80;
    if (colon) length = (size_t)(colon - host);
    snprintf(s->base, sizeof s->base, "%s", path);
    char *index = strstr(s->base, "dlc/DLCIndex");                           // the address of the first index: up to there
    if (index) *index = 0;
    const size_t end = strlen(s->base);
    if (end && s->base[end - 1] != '/' && end + 1 < sizeof s->base) strcat(s->base, "/");
    bool ok = length > 0 && length < sizeof s->host && strlen(path) + 2 < sizeof s->base && s->port > 0 && s->port < 65536;
    for (size_t i = 0; ok && i < length; i++) ok = isalnum((unsigned char)host[i]) || host[i] == '.' || host[i] == '-';
    for (const char *p = s->base; ok && *p; p++) ok = (unsigned char)*p > ' ' && (unsigned char)*p < 127;
    if (!ok) { snprintf(why, n, "Its address can't be read: %.80s", text); return false; }
    memcpy(s->host, host, length);
    s->host[length] = 0;
    return true;
}

bool script_read(const char *text, Script *s, char *why, size_t n) {
    memset(s, 0, sizeof *s);
    Reader *r = calloc(1, sizeof *r);
    if (!r) { snprintf(why, n, "Not enough memory."); return false; }
    read_names(r, text);
    const Value *address = NULL;
    int best = 0;
    for (int i = 0; i < r->count; i++) {
        const Value *v = &r->names[i];
        if (is_address(v)) {                          // "simpsons" in it and "base" or "url" in its name speak for one
            const int good = 1 + 4 * has(v->text, "simpsons") + 2 * has(v->name, "base") + has(v->name, "url");
            if (good >= best) { best = good; address = v; }
        }
        const bool all = !strncasecmp(v->name, "all", 3);
        if (v->kind == TRUTH && all && has(v->name, "lang")) s->all_languages = v->yes;
        if (v->kind == TRUTH && all && (has(v->name, "tier") || has(v->name, "size"))) s->all_tiers = v->yes;
        if (v->kind == WORDS && v->list && !strncasecmp(v->name, "lang", 4)) snprintf(s->languages, sizeof s->languages, "%s", v->text);
        if (v->kind == WORDS && v->list && !strncasecmp(v->name, "tier", 4)) snprintf(s->tiers, sizeof s->tiers, "%s", v->text);
    }
    bool ok = false;
    if (address) ok = take_address(address->text, s, why, n);
    else snprintf(why, n, "There is no address in it (a line like BASE_URL = \"http://...\").");
    free(r);
    return ok;
}

bool script_lists(const char *list, const char *word) {
    const size_t n = strlen(word);
    for (const char *p = strchr(list, ','); p && p[1]; p = strchr(p + 1, ',')) if (!strncasecmp(p + 1, word, n) && p[1 + n] == ',') return true;
    return false;
}

static char *file_text(const char *path) {
    FILE *f = fopen(path, "rb");
    enum { MOST = 1024 * 1024 };
    char *text = f ? calloc(1, MOST + 1) : NULL;
    if (text && !fread(text, 1, MOST, f)) { free(text); text = NULL; }
    if (f) fclose(f);
    return text;
}

bool script_find(const char *data, Script *s, char *why, size_t n) {
    snprintf(why, n, "There is no script (.py) in the folder.");
    DIR *d = opendir(data);
    time_t newest = 0;
    bool found = false;
    for (struct dirent *e; d && (e = readdir(d)); ) {
        const size_t len = strlen(e->d_name);
        if (len < 4 || strcasecmp(e->d_name + len - 3, ".py") || e->d_name[0] == '.') continue;
        char path[600], reason[200] = "";
        struct stat st;
        snprintf(path, sizeof path, "%s/%s", data, e->d_name);
        char *text = stat(path, &st) ? NULL : file_text(path);
        Script x;
        const bool good = text && script_read(text, &x, reason, sizeof reason);
        free(text);
        if (!good) {
            LOGW("script", "%s: %s", e->d_name, reason[0] ? reason : "can't be read");
            if (!found) snprintf(why, n, "%.40s: %s", e->d_name, reason[0] ? reason : "it can't be read.");
            continue;
        }
        if (found && st.st_mtime <= newest) continue;
        newest = st.st_mtime;
        found = true;
        *s = x;
        snprintf(s->file, sizeof s->file, "%s", e->d_name);
    }
    if (d) closedir(d);
    if (found) LOGI("script", "%s: http://%s:%d%s; languages %s (all: %d), sizes %s (all: %d)", s->file, s->host, s->port, s->base, s->languages, s->all_languages, s->tiers, s->all_tiers);
    return found;
}
