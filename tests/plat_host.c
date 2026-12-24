// The tests' platform: a PC.
#include <stdio.h>
#include "../src/platform.h"
#include <stdlib.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

const char *plat_data_dir(void) { const char *d = getenv("TSTO_DL_DIR"); return d && *d ? d : "test-data"; }
uint64_t plat_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000; }
void plat_sleep_ms(unsigned ms) { usleep(ms * 1000u); }
bool plat_disk_space(const char *path, uint64_t *total, uint64_t *avail) {
    struct statvfs v;
    if (statvfs(path, &v) != 0 && statvfs(".", &v) != 0) return false;
    *total = (uint64_t)v.f_blocks * v.f_frsize;
    *avail = (uint64_t)v.f_bavail * v.f_frsize;
    return true;
}
bool plat_net_ready(char *why, size_t n) {
    // tests can pretend the Wi-Fi is off: a file named "no-wifi" in the data folder
    char p[512];
    snprintf(p, sizeof p, "%s/no-wifi", plat_data_dir());
    if (access(p, F_OK) == 0) { snprintf(why, n, "not connected to Wi-Fi"); return false; }
    return true;
}
