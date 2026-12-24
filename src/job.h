#pragma once
// The download: plan it (EA's indexes, what the choice wants, what the memory card already has), then
// fetch what is missing on a few threads. Files go where TSTO Vita looks for them:
//   the indexes      ux0:data/tsto-vita/dlc/DLCIndex*.zip
//   the packages     ux0:data/tsto-vita/dlc/GROUP/FILE.zip
// Files already there and whole (a zip's end record) are kept, so stopping and starting again goes on
// where it was, and damaged copies (an empty file, a copy that stopped early) are fetched again.
#include "wants.h"
#include <pthread.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>

#define JOB_WORKERS 3

typedef enum { JOB_IDLE, JOB_PLANNING, JOB_READY, JOB_DOWNLOADING, JOB_DONE, JOB_FAILED } JobPhase;

typedef struct {
    JobPhase phase;
    char status[200];               // what it is doing, for the screen
    char error[200];                // JOB_FAILED: why
    // the plan
    int packages, present, todo;    // what the choice wants; already on the card; to fetch
    uint64_t want_bytes, todo_bytes;
    int indexes;                    // per-version indexes read
    bool used_card_index;           // the master index could not be fetched: the card's copy was used
    uint64_t free_bytes;            // on the memory card (0: unknown)
    bool from_list;                 // the files the game asked for (missing-content.txt), sizes unknown
    bool replace_all;               // this download fetches everything again, also files already there
    int asked;                      // from_list: files the game named
    char learned_tiers[96];         // from_list: sizes the game asked for that Lite did not take yet
    char extra_tiers[96];           // from_list: all the extra sizes now (to remember in the settings)
    // the download
    uint64_t done_bytes;            // arrived so far
    int files_done, files_failed, files_absent;
    char current[JOB_WORKERS][176];
    bool waiting_wifi;
    bool stopped;
    uint64_t started_ms;
} JobView;

typedef struct {
    Choice choice;
    volatile int stop;
    pthread_mutex_t lock;
    JobView v;
    PackageList want;
    int *todo;
    int next;
    pthread_t threads[JOB_WORKERS + 1];
    int nthreads;
    int running;
    int slots;
    FILE *report;
} Job;

void job_init(Job *j);
void job_free(Job *j);
void job_plan(Job *j, const Choice *c);   // starts planning on a thread: JOB_PLANNING, then JOB_READY or JOB_FAILED
// Plans the files TSTO Vita asked for and did not find (<data>/missing-content.txt): JOB_READY or JOB_FAILED.
void job_plan_missing(Job *j, const Choice *c);   // c: languages and extra sizes; Lite's rule
int job_missing_count(void);              // lines in missing-content.txt
void job_download(Job *j);                // after JOB_READY: JOB_DOWNLOADING, then JOB_DONE
// The same, but every file of the plan is fetched again, also those already on the card (replacing them)
void job_download_all(Job *j);
void job_stop(Job *j);                    // asks the threads to stop (what is complete stays)
bool job_running(Job *j);                 // a thread still works
void job_view(Job *j, JobView *out);      // a copy for the screen

// Where rel goes on the card / whether a whole copy is there (out: its path)
void job_dest(const char *rel, char *out, size_t n);
bool job_on_card(const char *rel, char *out, size_t n);
