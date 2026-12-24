// Tests of the downloader on a PC, against tests/fake_ea.py (started by tests/run_tests.sh).
// Environment: TSTO_TEST_ROOT (fake_ea.py's folder), TSTO_TEST_PORT.
#include "../src/arrange.h"
#include "../src/http.h"
#include "../src/job.h"
#include "../src/log.h"
#include "../src/platform.h"
#include "../src/script.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int g_fail, g_pass;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
static const char *g_root;
static char g_card[512];

static char *read_all(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)len + 1);
    *n = fread(b, 1, (size_t)len, f);
    b[*n] = 0;
    fclose(f);
    return b;
}

static void wait_job(Job *j, int timeout_s) {
    for (int i = 0; i < timeout_s * 20 && job_running(j); i++) plat_sleep_ms(50);
}

// The job's list must be exactly the expected one
static bool same_list(Job *j, const char *expect_file) {
    char p[600];
    snprintf(p, sizeof p, "%s/%s", g_root, expect_file);
    size_t n;
    char *t = read_all(p, &n);
    if (!t) return false;
    int expected = 0;
    bool all_in = true;
    for (char *line = strtok(t, "\n"); line; line = strtok(NULL, "\n")) {
        expected++;
        bool found = false;
        for (int i = 0; i < j->want.n && !found; i++) found = !strcmp(j->want.p[i].rel, line);
        if (!found) { printf("  missing from the plan: %s\n", line); all_in = false; }
    }
    free(t);
    if (expected != j->want.n) printf("  plan has %d, expected %d\n", j->want.n, expected);
    return all_in && expected == j->want.n;
}

static bool same_file(const char *rel) {
    char a[600], b[600];
    snprintf(a, sizeof a, "%s/dlc/%s", g_card, rel);
    snprintf(b, sizeof b, "%s/server/%s", g_root, rel);
    size_t na, nb;
    char *x = read_all(a, &na), *y = read_all(b, &nb);
    bool same = x && y && na == nb && !memcmp(x, y, na);
    free(x);
    free(y);
    return same;
}

static int requests_for(const char *rel) {
    char p[600];
    snprintf(p, sizeof p, "%s/requests.log", g_root);
    size_t n;
    char *t = read_all(p, &n);
    int c = 0;
    for (char *line = t ? strtok(t, "\n") : NULL; line; line = strtok(NULL, "\n")) {
        size_t l = strlen(line), r = strlen(rel);
        c += l >= r && !strcmp(line + l - r, rel);
    }
    free(t);
    return c;
}

static Choice choice(bool full, const char *langs) {
    Choice c;
    memset(&c, 0, sizeof c);
    c.mode = full ? FULL : LITE;
    if (!langs) c.all_languages = true;
    for (int i = 0; langs && i < LANG_COUNT; i++) if (strstr(langs, g_lang_codes[i])) c.lang[i] = true;
    return c;
}

static void test_lite_download(void) {
    Job j;
    job_init(&j);
    Choice c = choice(false, "en");
    job_plan(&j, &c);
    wait_job(&j, 60);
    JobView v;
    job_view(&j, &v);
    CHECK(v.phase == JOB_READY);
    CHECK(same_list(&j, "expect_lite_en.txt"));
    CHECK(v.indexes == 2);                                  // the two 4.69 indexes on the server
    CHECK(v.present == 1 && v.todo == v.packages - 1);     // one whole file on the card; damaged ones count as missing
    CHECK(v.todo_bytes > 0 && v.free_bytes > 0);
    char idx[600];
    snprintf(idx, sizeof idx, "%s/dlc/DLCIndex.zip", g_card);
    CHECK(zip_file_ok(idx, NULL));                          // the master index where tsto-vita looks
    snprintf(idx, sizeof idx, "%s/dlc/DLCIndex-v4_69_TEST_PATCH2-r1-AAAA.zip", g_card);
    CHECK(zip_file_ok(idx, NULL));
    CHECK(requests_for("DLCIndex-v4_10_OLD-r9-CCCC.zip") == 0);     // lite skips other versions

    job_download(&j);
    wait_job(&j, 120);
    job_view(&j, &v);
    CHECK(v.phase == JOB_DONE && !v.stopped);
    CHECK(v.files_absent == 1 && v.files_failed == 0 && v.files_done == v.todo - 1);   // "lost" is not on the server
    int same = 0;
    for (int i = 0; i < j.want.n; i++) if (strstr(j.want.p[i].rel, "Lost") || same_file(j.want.p[i].rel)) same++;
    CHECK(same == j.want.n);                                // every file arrived whole, damaged ones replaced
    char rp[600];
    snprintf(rp, sizeof rp, "%s/dlc-download-report.txt", g_card);
    size_t n;
    char *rep = read_all(rp, &n);
    CHECK(rep && strstr(rep, "not on the server: 4_69_Lost_H9/lost-r1.zip"));
    free(rep);
    // a second run finds everything there
    job_plan(&j, &c);
    wait_job(&j, 60);
    job_view(&j, &v);
    CHECK(v.phase == JOB_READY && v.todo == 1);             // only the one the server lacks
    job_free(&j);
}

static void test_choices(void) {
    struct { bool full; const char *langs; const char *expect; } cases[] = {
        {false, "fr de", "expect_lite_fr_de.txt"}, {true, NULL, "expect_full_all.txt"}, {true, "en", "expect_full_en.txt"}};
    for (size_t k = 0; k < sizeof cases / sizeof cases[0]; k++) {
        Job j;
        job_init(&j);
        Choice c = choice(cases[k].full, cases[k].langs);
        job_plan(&j, &c);
        wait_job(&j, 60);
        JobView v;
        job_view(&j, &v);
        CHECK(v.phase == JOB_READY);
        CHECK(same_list(&j, cases[k].expect));
        if (cases[k].full) CHECK(v.indexes == 3);           // the listed index the server lacks is skipped
        job_free(&j);
    }
}

static void test_stop(void) {
    // a full download stopped early: it ends soon and leaves no half files
    Job j;
    job_init(&j);
    Choice c = choice(true, NULL);
    job_plan(&j, &c);
    wait_job(&j, 60);
    // the big file first
    PackageList *l = &j.want;
    if (l->n < l->cap) { snprintf(l->p[l->n].rel, sizeof l->p[0].rel, "Big_H1/big.zip"); l->p[l->n].kb = 6144; j.todo[0] = l->n; l->n++; }
    job_download(&j);
    plat_sleep_ms(500);
    job_stop(&j);
    uint64_t t = plat_ms();
    wait_job(&j, 30);
    JobView v;
    job_view(&j, &v);
    CHECK(v.phase == JOB_DONE && v.stopped);
    CHECK(plat_ms() - t < 5000);
    char p[600];
    snprintf(p, sizeof p, "%s/dlc/Big_H1/big.zip.part", g_card);
    struct stat st;
    CHECK(stat(p, &st) != 0);
    snprintf(p, sizeof p, "%s/dlc/Big_H1/big.zip", g_card);
    CHECK(stat(p, &st) != 0);
    job_free(&j);
}

static void test_no_wifi(void) {
    char p[600];
    snprintf(p, sizeof p, "%s/no-wifi", g_card);
    FILE *f = fopen(p, "w");
    fclose(f);
    Job j;
    job_init(&j);
    Choice c = choice(false, "en");
    job_plan(&j, &c);
    wait_job(&j, 30);
    JobView v;
    job_view(&j, &v);
    CHECK(v.phase == JOB_FAILED && strstr(v.error, "Wi-Fi"));
    remove(p);
    job_free(&j);
    // the server not answering at all
    http_set_server("127.0.0.1", 1, "/");
    snprintf(p, sizeof p, "%s/dlc/DLCIndex.zip", g_card);
    char keep[600];
    snprintf(keep, sizeof keep, "%s.keep", p);
    rename(p, keep);                                        // and no copy on the card either
    job_init(&j);
    job_plan(&j, &c);
    wait_job(&j, 60);
    job_view(&j, &v);
    CHECK(v.phase == JOB_FAILED && strstr(v.error, "could not be reached"));
    job_free(&j);
    rename(keep, p);
}


static void put_bytes(const char *path, const char *bytes, size_t n) {
    char p[700];
    snprintf(p, sizeof p, "%s", path);
    for (char *s = p + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(p, 0777); *s = '/'; }
    FILE *f = fopen(path, "wb");
    if (f) { fwrite(bytes, 1, n, f); fclose(f); }
}



// The plan's file i (a lite package), its path on the card
static const char *pick(Job *j, int i, char *card_path, size_t n) {
    snprintf(card_path, n, "%s/dlc/%s", g_card, j->want.p[i].rel);
    return j->want.p[i].rel;
}

// "Replace everything": files already there are fetched again
static void test_replace_all(void) {
    Job j;
    job_init(&j);
    Choice c = choice(false, "en");
    job_plan(&j, &c);
    wait_job(&j, 60);
    JobView v;
    job_view(&j, &v);
    CHECK(v.phase == JOB_READY && v.todo == 1 && v.present == v.packages - 1);
    char path[600];
    const char *rel = pick(&j, 0, path, sizeof path);
    if (strstr(rel, "Lost")) rel = pick(&j, 1, path, sizeof path);
    int before = requests_for(rel);
    put_bytes(path, "not a zip", 9);                        // even a file that is there (here damaged) is replaced
    job_download_all(&j);
    wait_job(&j, 120);
    job_view(&j, &v);
    CHECK(v.phase == JOB_DONE && v.replace_all && v.todo == v.packages);
    CHECK(v.files_done == v.packages - 1 && v.files_absent == 1 && v.files_failed == 0);
    CHECK(requests_for(rel) == before + 1 && same_file(rel));
    job_free(&j);
}

// The files the game asked for (missing-content.txt from TSTO Vita)
static void test_missing_list(void) {
    char lst[600], other[600] = "", line[600];
    snprintf(lst, sizeof lst, "%s/missing-content.txt", g_card);
    // a package of the old index (lite never takes it) that the server has
    char dir[600];
    snprintf(dir, sizeof dir, "%s/server/4_10_Group0_H0000", g_root);
    char cmd[700];
    snprintf(cmd, sizeof cmd, "ls %s | head -1", dir);
    FILE *ls = popen(cmd, "r");
    if (ls && fgets(line, sizeof line, ls)) { line[strcspn(line, "\n")] = 0; snprintf(other, sizeof other, "4_10_Group0_H0000/%s", line); }
    if (ls) pclose(ls);
    CHECK(other[0]);
    Job j;
    job_init(&j);
    Choice c = choice(false, "en");
    job_plan(&j, &c);                                       // to know a file that is on the card
    wait_job(&j, 60);
    char path[600];
    const char *have = pick(&j, 0, path, sizeof path);
    if (strstr(have, "Lost")) have = pick(&j, 1, path, sizeof path);
    char have_copy[200];
    snprintf(have_copy, sizeof have_copy, "%s", have);
    FILE *f = fopen(lst, "w");
    fprintf(f, "%s\n%s\n4_69_Nowhere_Q1/none-r1-x.zip\n../outside.zip\n", other, have_copy);
    fclose(f);
    CHECK(job_missing_count() == 3);
    job_plan_missing(&j, &c);
    wait_job(&j, 60);
    JobView v;
    job_view(&j, &v);
    CHECK(v.phase == JOB_READY && v.from_list && v.asked == 3 && v.todo == 3);   // the two named + "lost" of Lite (EA lacks it)
    job_download(&j);
    wait_job(&j, 60);
    job_view(&j, &v);
    CHECK(v.phase == JOB_DONE && v.files_done == 1 && v.files_absent == 2);
    CHECK(same_file(other));
    size_t n;
    char *t = read_all(lst, &n);                            // only the one EA lacks is still listed
    CHECK(t && !strcmp(t, "4_69_Nowhere_Q1/none-r1-x.zip\n"));
    free(t);
    CHECK(job_missing_count() == 1);
    job_free(&j);
}

// The game asked for a file of a size Lite does not take: that whole size is added
static void test_learned_size(void) {
    char tier[16];
    CHECK(index_tier_of("4_6_2r1_XMAS2013_Takedown/BGDLCMenu-iphone-r65332-590BB3C1.zip", tier, sizeof tier) && !strcmp(tier, "iphone"));
    CHECK(index_tier_of("X/movie-android-intro-ipad3-en-r1-AB.zip", tier, sizeof tier) && !strcmp(tier, "ipad3"));
    CHECK(index_tier_of("X/Shadows-100-r146180-0D2B882C.zip", tier, sizeof tier) && !strcmp(tier, "100"));
    CHECK(!index_tier_of("X/gamescripts-r497432-LYOXW1QI.zip", tier, sizeof tier));
    CHECK(index_base_tier("iphone") && !index_base_tier("retina"));
    CHECK(index_base_tier("25") && !index_base_tier("ipad3") && !index_base_tier("100"));   // the Vita's sizes (1.5)
    char p[600], line[300] = "";
    snprintf(p, sizeof p, "%s/retina_one.txt", g_root);
    FILE *f = fopen(p, "r");
    if (f) { if (fgets(line, sizeof line, f)) line[strcspn(line, "\n")] = 0; fclose(f); }
    CHECK(line[0]);
    char lst[600];
    snprintf(lst, sizeof lst, "%s/missing-content.txt", g_card);
    f = fopen(lst, "w");
    fprintf(f, "%s\n", line);
    fclose(f);
    Job j;
    job_init(&j);
    Choice c = choice(false, "en");
    job_plan_missing(&j, &c);
    wait_job(&j, 60);
    JobView v;
    job_view(&j, &v);
    CHECK(v.phase == JOB_READY && v.asked == 1 && !strcmp(v.learned_tiers, "retina") && !strcmp(v.extra_tiers, "retina"));
    CHECK(same_list(&j, "expect_lite_en_retina.txt"));
    job_download(&j);
    wait_job(&j, 120);
    job_view(&j, &v);
    CHECK(v.phase == JOB_DONE && v.files_failed == 0 && same_file(line));
    CHECK(job_missing_count() == 0);                         // fetched: off the list
    c.extra_tiers[0] = 0;
    snprintf(c.extra_tiers, sizeof c.extra_tiers, "retina");   // Lite with the learned size: nothing new to learn
    f = fopen(lst, "w");
    fprintf(f, "%s\n", line);
    fclose(f);
    job_plan_missing(&j, &c);
    wait_job(&j, 60);
    job_view(&j, &v);
    CHECK(v.phase == JOB_READY && !v.learned_tiers[0] && v.todo == 1);   // only "lost", which EA lacks
    remove(lst);
    job_free(&j);
}

// The user's script: found on the card, its address used, its languages and sizes
static void test_script(void) {
    Script x;
    char why[200] = "";
    CHECK(script_find(g_card, &x, why, sizeof why) && !strcmp(x.file, "downloadDlcs.py") && !x.all_languages && !x.all_tiers);
    CHECK(script_lists(x.tiers, "100") && !script_lists(x.tiers, "10") && !script_lists(x.tiers, "25") && script_lists(x.languages, "DE"));
    http_set_server(x.host, x.port, x.base);
    Job j;
    job_init(&j);
    Choice c = { .mode = AS_SCRIPT };
    snprintf(c.script_languages, sizeof c.script_languages, "%s", x.languages);
    snprintf(c.script_tiers, sizeof c.script_tiers, "%s", x.tiers);
    job_plan(&j, &c);
    wait_job(&j, 60);
    JobView v;
    job_view(&j, &v);
    CHECK(v.phase == JOB_READY && same_list(&j, "expect_script.txt"));
    job_free(&j);
}

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    log_open("/dev/stderr");
    g_root = getenv("TSTO_TEST_ROOT");
    if (!g_root) return 2;
    snprintf(g_card, sizeof g_card, "%s", plat_data_dir());
    Script x;
    char why[200];
    CHECK(script_find(g_card, &x, why, sizeof why));
    http_set_server(x.host, x.port, x.base);
    test_lite_download();
    test_replace_all();
    test_missing_list();
    test_learned_size();
    test_choices();
    test_script();
    test_stop();
    test_no_wifi();
    printf("downloads: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
