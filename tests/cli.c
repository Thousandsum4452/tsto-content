// arrange() on a PC:  cli DATA move|look   prints the result (tests/test.py)
#include "../src/arrange.h"
#include <stdio.h>
#include <string.h>

static int g_left = -1;                              // so many calls until "stop"; -1: never
static bool progress(const char *what, float fraction, void *user) {
    (void)what, (void)user;
    if (fraction < 0 || fraction > 1) printf("BAD fraction %f\n", (double)fraction);
    return g_left < 0 || g_left-- > 0;
}
int main(int argc, char **argv) {
    ArrangeResult r;
    if (argc > 3) sscanf(argv[3], "%d", &g_left);
    arrange(argv[1], !strcmp(argv[2], "move"), progress, NULL, &r);
    printf("end %d files %d total %d in_place %d moved %d installed %d missing %d damaged %d other_size %d not_moved %d not_used %d copies %d\n",
           r.end, r.files, r.total, r.in_place, r.moved, r.installed, r.missing, r.damaged, r.other_size, r.not_moved, r.not_used, r.copies);
    for (int i = 0; r.names && i < r.missing; i++) printf("- %s\n", r.names[i]);
    arrange_free(&r);
    return 0;
}
