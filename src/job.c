// Planning and running the download (see job.h).
#include "job.h"
#include "http.h"
#include "log.h"
#include "platform.h"
#include "zip.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define TRIES 4

void job_init(Job *j) {
    memset(j, 0, sizeof *j);
    pthread_mutex_init(&j->lock, NULL);
}

void job_free(Job *j) {
    packages_free(&j->want);
    free(j->todo);
    j->todo = NULL;
}

static void set_status(Job *j, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void set_status(Job *j, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    pthread_mutex_lock(&j->lock);
    vsnprintf(j->v.status, sizeof j->v.status, fmt, ap);
    pthread_mutex_unlock(&j->lock);
    va_end(ap);
}

static void fail(Job *j, const char *msg) {
    LOGE("plan", "%s", msg);
    pthread_mutex_lock(&j->lock);
    snprintf(j->v.error, sizeof j->v.error, "%s", msg);
    j->v.phase = JOB_FAILED;
    pthread_mutex_unlock(&j->lock);
}

void job_dest(const char *rel, char *out, size_t n) {
    if (!strncmp(rel, "dlc/", 4)) snprintf(out, n, "%s/%s", plat_data_dir(), rel);     // .../dlc/DLCIndex.zip
    else snprintf(out, n, "%s/dlc/%s", plat_data_dir(), rel);                          // .../dlc/GROUP/FILE.zip
}

// The places TSTO Vita looks first: <data>/<rel>, then <data>/dlc/<rel>
bool job_on_card(const char *rel, char *out, size_t n) {
    snprintf(out, n, "%s/%s", plat_data_dir(), rel);
    if (zip_file_ok(out, NULL)) return true;
    snprintf(out, n, "%s/dlc/%s", plat_data_dir(), rel);
    return zip_file_ok(out, NULL);
}

// The text of the one file in a small zip (an index); free() it
static char *zip_text(const char *path, size_t *len) {
    Zip z;
    if (!zip_open(&z, path)) return NULL;
    char *data = zip_read(&z, &z.entries[0], len), *text = data ? malloc(*len + 1) : NULL;
    if (text) { memcpy(text, data, *len); text[*len] = 0; }
    free(data);
    zip_close(&z);
    return text;
}

static HttpResult fetch(Job *j, const char *rel, const char *dest, char *why, size_t n) {
    HttpResult r = HTTP_FAILED;
    for (int t = 0; t < TRIES && !j->stop; t++) {
        r = http_download(rel, dest, NULL, NULL, &j->stop, why, n);
        if (r != HTTP_FAILED) break;
        LOGW("plan", "%s: try %d: %s", rel, t + 1, why);
        plat_sleep_ms((unsigned)(2000 * t + 1000));
    }
    return r;
}

// The master index (fresh; the card's copy if the server can't be reached) and the indexes the choice wants, into
// j->want. False (j failed or stopped) when nothing could be read.
static bool plan_indexes(Job *j) {
    char why[200], path[600];
    set_status(j, "Reading the content index...");
    job_dest("dlc/DLCIndex.zip", path, sizeof path);
    HttpResult r = fetch(j, "dlc/DLCIndex.zip", path, why, sizeof why);
    if (j->stop) return false;
    if (r != HTTP_OK) {
        LOGW("plan", "the master index: %s", why);
        if (!job_on_card("dlc/DLCIndex.zip", path, sizeof path)) {
            char msg[200];
            snprintf(msg, sizeof msg, "The server could not be reached (%s).", why);
            fail(j, msg);
            return false;
        }
        j->v.used_card_index = true;
    }
    size_t len = 0;
    char *master = zip_text(path, &len);
    if (!master) { fail(j, "The content index could not be read (damaged download?)."); return false; }
    static char names[512][176];
    int nidx = index_list_indexes(master, names, 512);
    free(master);
    LOGI("plan", "the master index names %d indexes", nidx);

    int used = 0;
    for (int i = 0; i < nidx && !j->stop; i++) {
        if (!index_wanted(names[i], &j->choice)) continue;
        set_status(j, "Reading index %d of %d: %s", i + 1, nidx, names[i] + 4);
        if (!job_on_card(names[i], path, sizeof path)) {
            job_dest(names[i], path, sizeof path);
            r = fetch(j, names[i], path, why, sizeof why);
            if (r != HTTP_OK) { LOGW("plan", "%s: %s", names[i], why); continue; }
        }
        char *xml = zip_text(path, &len);
        if (!xml) { LOGW("plan", "%s could not be read", names[i]); continue; }
        int before = j->want.n;
        int all = index_add_packages(xml, len, &j->choice, &j->want);
        free(xml);
        used++;
        LOGI("plan", "%s: %d packages, %d new for this choice", names[i], all, j->want.n - before);
    }
    if (j->stop) return false;
    if (!used) { fail(j, "None of the content indexes could be read."); return false; }
    j->v.indexes = used;
    return true;
}

// What the card already has: j->todo, then JOB_READY
static void plan_check_card(Job *j);

static void *plan_thread(void *u) {
    Job *j = u;
    char why[200];
    set_status(j, "Checking the Wi-Fi...");
    if (!plat_net_ready(why, sizeof why)) {
        fail(j, "The Vita is not connected to Wi-Fi. Connect it in Settings > Network, then try again.");
        goto out;
    }
    if (!plan_indexes(j)) { if (j->stop) goto stopped; goto out; }
    plan_check_card(j);
    if (j->stop) goto stopped;
    goto out;
stopped:
    fail(j, "Stopped.");
out:
    pthread_mutex_lock(&j->lock);
    j->running--;
    pthread_mutex_unlock(&j->lock);
    return NULL;
}

static void plan_check_card(Job *j) {
    char path[600];
    // What the card already has
    j->todo = malloc((size_t)(j->want.n ? j->want.n : 1) * sizeof *j->todo);
    int ntodo = 0, present = 0;
    uint64_t want_bytes = 0, todo_bytes = 0;
    for (int i = 0; i < j->want.n && !j->stop; i++) {
        if (i % 50 == 0) set_status(j, "Checking your memory card: %d of %d files", i, j->want.n);
        uint64_t b = (uint64_t)j->want.p[i].kb * 1024;
        want_bytes += b;
        if (job_on_card(j->want.p[i].rel, path, sizeof path)) present++;
        else { j->todo[ntodo++] = i; todo_bytes += b; }
    }
    if (j->stop) return;
    uint64_t total = 0, avail = 0;
    plat_disk_space(plat_data_dir(), &total, &avail);
    pthread_mutex_lock(&j->lock);
    j->v.packages = j->want.n;
    j->v.present = present;
    j->v.todo = ntodo;
    j->v.want_bytes = want_bytes;
    j->v.todo_bytes = todo_bytes;
    j->v.free_bytes = avail;
    j->v.phase = JOB_READY;
    snprintf(j->v.status, sizeof j->v.status, "Ready");
    pthread_mutex_unlock(&j->lock);
    LOGI("plan", "%d files wanted (%llu MB), %d on the card, %d to fetch (%llu MB), %llu MB free",
         j->want.n, (unsigned long long)(want_bytes >> 20), present, ntodo, (unsigned long long)(todo_bytes >> 20),
         (unsigned long long)(avail >> 20));
}

// ---- the files the game asked for ------------------------------------------------------------------------
static void missing_path(char *out, size_t n) { snprintf(out, n, "%s/missing-content.txt", plat_data_dir()); }

static bool rel_ok(const char *rel) {
    return rel[0] && rel[0] != '/' && !strstr(rel, "..") && !strchr(rel, ':') && strlen(rel) < 170;
}

int job_missing_count(void) {
    char p[512], line[512];
    missing_path(p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f) return 0;
    int n = 0;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        n += rel_ok(line);
    }
    fclose(f);
    return n;
}

// Rewrites missing-content.txt without the files that are now on the card
static void missing_prune(void) {
    char p[512], tmp[520], line[512], card[600];
    missing_path(p, sizeof p);
    snprintf(tmp, sizeof tmp, "%s.new", p);
    FILE *in = fopen(p, "r");
    if (!in) return;
    FILE *out = fopen(tmp, "w");
    if (!out) { fclose(in); return; }
    int kept = 0;
    while (fgets(line, sizeof line, in)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!rel_ok(line) || job_on_card(line, card, sizeof card)) continue;
        fprintf(out, "%s\n", line);
        kept++;
    }
    fclose(in);
    fclose(out);
    remove(p);
    if (kept) rename(tmp, p);
    else remove(tmp);
    LOGI("get", "missing-content.txt: %d still missing", kept);
}

static void *plan_missing_thread(void *u) {
    Job *j = u;
    char why[200], path[600], line[512];
    set_status(j, "Checking the Wi-Fi...");
    if (!plat_net_ready(why, sizeof why)) {
        fail(j, "The Vita is not connected to Wi-Fi. Connect it in Settings > Network, then try again.");
        goto out;
    }
    missing_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) { fail(j, "TSTO Vita has not asked for any missing files (no missing-content.txt)."); goto out; }
    // The files themselves, and the sizes they name: a game that asks for one "iphone" menu asks for all
    // of them, so every file of that size in the 4.69 indexes is planned too (not one per game start).
    static char asked[512][176];
    int nasked = 0;
    char learned[96] = "";
    while (fgets(line, sizeof line, f) && nasked < 512) {
        line[strcspn(line, "\r\n")] = 0;
        if (!rel_ok(line)) continue;
        snprintf(asked[nasked++], sizeof asked[0], "%s", line);
        char tier[16];
        if (index_tier_of(line, tier, sizeof tier) && !index_base_tier(tier) &&
            !strstr(j->choice.extra_tiers, tier) && !strstr(learned, tier) && strlen(learned) + strlen(tier) + 2 < sizeof learned)
            snprintf(learned + strlen(learned), sizeof learned - strlen(learned), "%s%s", learned[0] ? "," : "", tier);
    }
    fclose(f);
    if (learned[0]) {
        size_t l = strlen(j->choice.extra_tiers);
        snprintf(j->choice.extra_tiers + l, sizeof j->choice.extra_tiers - l, "%s%s", l ? "," : "", learned);
        LOGI("plan", "the game asked for files of the size(s) %s: those are added to Lite", learned);
    }
    pthread_mutex_lock(&j->lock);
    snprintf(j->v.learned_tiers, sizeof j->v.learned_tiers, "%s", learned);
    snprintf(j->v.extra_tiers, sizeof j->v.extra_tiers, "%s", j->choice.extra_tiers);
    j->v.asked = nasked;
    j->v.from_list = true;
    pthread_mutex_unlock(&j->lock);
    if (!plan_indexes(j)) {
        if (j->stop) { fail(j, "Stopped."); goto out; }
        pthread_mutex_lock(&j->lock);              // no index: just the files the game named
        j->v.phase = JOB_PLANNING;
        j->v.error[0] = 0;
        pthread_mutex_unlock(&j->lock);
        LOGW("plan", "no index could be read: only the files the game named");
    }
    for (int i = 0; i < nasked; i++) packages_add(&j->want, asked[i], 0);   // once: an index's size is kept
    plan_check_card(j);
    if (j->stop) fail(j, "Stopped.");
    else LOGI("plan", "the game asked for %d files", nasked);
out:
    pthread_mutex_lock(&j->lock);
    j->running--;
    pthread_mutex_unlock(&j->lock);
    return NULL;
}
static void start_thread(Job *j, void *(*fn)(void *)) {
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 256 * 1024);
    pthread_mutex_lock(&j->lock);
    j->running++;
    pthread_mutex_unlock(&j->lock);
    if (pthread_create(&j->threads[j->nthreads], &a, fn, j) == 0) j->nthreads++;
    else { pthread_mutex_lock(&j->lock); j->running--; pthread_mutex_unlock(&j->lock); LOGE("job", "no thread"); }
    pthread_attr_destroy(&a);
}

static void join_all(Job *j) {
    for (int i = 0; i < j->nthreads; i++) pthread_join(j->threads[i], NULL);
    j->nthreads = 0;
}

void job_plan(Job *j, const Choice *c) {
    join_all(j);
    job_free(j);
    j->choice = *c;
    j->stop = 0;
    j->next = 0;
    memset(&j->v, 0, sizeof j->v);
    j->v.phase = JOB_PLANNING;
    LOGI("plan", "mode %s, languages: %s", c->mode == FULL ? "full" : c->mode == LITE ? "lite" : "as the script", c->all_languages ? "all" : "chosen");
    start_thread(j, plan_thread);
}

void job_plan_missing(Job *j, const Choice *c) {
    join_all(j);
    job_free(j);
    j->choice = *c;
    j->choice.mode = LITE;                      // the game's own version and sizes: Lite's rule
    j->stop = 0;
    j->next = 0;
    memset(&j->v, 0, sizeof j->v);
    j->v.phase = JOB_PLANNING;
    LOGI("plan", "the files the game asked for");
    start_thread(j, plan_missing_thread);
}

// ---- downloading -----------------------------------------------------------------------------------------------
static void progress(void *u, int64_t bytes) {
    Job *j = u;
    pthread_mutex_lock(&j->lock);
    j->v.done_bytes = (uint64_t)((int64_t)j->v.done_bytes + bytes);
    pthread_mutex_unlock(&j->lock);
}

static void report(Job *j, const char *what, const char *rel, const char *why) {
    pthread_mutex_lock(&j->lock);
    if (j->report) { fprintf(j->report, "%s: %s (%s)\n", what, rel, why); fflush(j->report); }
    pthread_mutex_unlock(&j->lock);
}

static void *worker(void *u) {
    Job *j = u;
    pthread_mutex_lock(&j->lock);
    int slot = j->slots++ % JOB_WORKERS;               // the line on the screen this thread fills
    pthread_mutex_unlock(&j->lock);
    char why[200], dest[600];
    for (;;) {
        pthread_mutex_lock(&j->lock);
        int i = j->stop || j->next >= j->v.todo ? -1 : j->todo[j->next++];
        if (i >= 0) snprintf(j->v.current[slot], sizeof j->v.current[0], "%s", j->want.p[i].rel);
        pthread_mutex_unlock(&j->lock);
        if (i < 0) break;
        const char *rel = j->want.p[i].rel;
        job_dest(rel, dest, sizeof dest);
        HttpResult r = HTTP_FAILED;
        for (int t = 0; t < TRIES && !j->stop; t++) {
            while (!j->stop && !plat_net_ready(why, sizeof why)) {       // Wi-Fi gone: wait for it
                pthread_mutex_lock(&j->lock);
                j->v.waiting_wifi = true;
                pthread_mutex_unlock(&j->lock);
                plat_sleep_ms(2000);
            }
            pthread_mutex_lock(&j->lock);
            j->v.waiting_wifi = false;
            pthread_mutex_unlock(&j->lock);
            r = http_download(rel, dest, progress, j, &j->stop, why, sizeof why);
            if (r != HTTP_FAILED) break;
            LOGW("get", "%s: try %d: %s", rel, t + 1, why);
            for (int w = 0; w < 2 * t + 1 && !j->stop; w++) plat_sleep_ms(1000);
        }
        pthread_mutex_lock(&j->lock);
        if (r == HTTP_OK) j->v.files_done++;
        else if (r == HTTP_NOT_THERE) j->v.files_absent++;
        else if (r == HTTP_FAILED) j->v.files_failed++;
        pthread_mutex_unlock(&j->lock);
        if (r == HTTP_OK) LOGI("get", "%s (%u KB)", rel, j->want.p[i].kb);
        else if (r == HTTP_NOT_THERE) { LOGW("get", "%s: %s", rel, why); report(j, "not on the server", rel, why); }
        else if (r == HTTP_FAILED) { LOGW("get", "%s: gave up: %s", rel, why); report(j, "failed", rel, why); }
    }
    pthread_mutex_lock(&j->lock);
    j->v.current[slot][0] = 0;
    if (--j->running == 0) {
        j->v.phase = JOB_DONE;
        j->v.stopped = j->stop != 0;
        if (j->report) {
            fprintf(j->report, "\n%s: %d fetched, %d failed, %d not on the server, %d of %d still to do\n",
                    j->v.stopped ? "Stopped" : "Finished", j->v.files_done, j->v.files_failed, j->v.files_absent,
                    j->v.todo - j->next, j->v.todo);
            fclose(j->report);
            j->report = NULL;
        }
        LOGI("get", "%s: %d fetched, %d failed, %d not on the server", j->v.stopped ? "stopped" : "finished",
             j->v.files_done, j->v.files_failed, j->v.files_absent);
        if (j->v.from_list) missing_prune();
    }
    pthread_mutex_unlock(&j->lock);
    return NULL;
}

void job_download_all(Job *j) {
    if (j->v.phase != JOB_READY) return;
    pthread_mutex_lock(&j->lock);
    j->v.todo = 0;
    j->v.todo_bytes = 0;
    for (int i = 0; i < j->want.n; i++) {
        j->todo[j->v.todo++] = i;
        j->v.todo_bytes += (uint64_t)j->want.p[i].kb * 1024;
    }
    j->v.replace_all = true;
    pthread_mutex_unlock(&j->lock);
    LOGI("get", "replacing everything: %d files", j->v.todo);
    job_download(j);
}

void job_download(Job *j) {
    join_all(j);
    if (j->v.phase != JOB_READY) return;
    char p[512];
    snprintf(p, sizeof p, "%s/dlc-download-report.txt", plat_data_dir());
    j->report = fopen(p, "w");
    if (j->report) fprintf(j->report, "TSTO Content: %s%s, %d files to fetch\n\n",
                           j->v.from_list ? "the files the game asked for" : j->choice.mode == FULL ? "full" : j->choice.mode == LITE ? "lite" : "as the script says",
                           j->v.replace_all ? ", replacing everything" : "", j->v.todo);
    j->stop = 0;
    j->next = 0;
    j->v.phase = JOB_DOWNLOADING;
    j->v.started_ms = plat_ms();
    j->slots = 0;
    memset(j->v.current, 0, sizeof j->v.current);
    if (!j->v.todo) {
        j->v.phase = JOB_DONE;
        if (j->report) { fclose(j->report); j->report = NULL; }
        return;
    }
    LOGI("get", "fetching %d files (%llu MB)", j->v.todo, (unsigned long long)(j->v.todo_bytes >> 20));
    int n = j->v.todo < JOB_WORKERS ? j->v.todo : JOB_WORKERS;
    for (int i = 0; i < n; i++) start_thread(j, worker);
}

void job_stop(Job *j) { j->stop = 1; }

bool job_running(Job *j) {
    pthread_mutex_lock(&j->lock);
    bool r = j->running > 0;
    pthread_mutex_unlock(&j->lock);
    return r;
}

void job_view(Job *j, JobView *out) {
    pthread_mutex_lock(&j->lock);
    *out = j->v;
    pthread_mutex_unlock(&j->lock);
}
