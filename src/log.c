#include "log.h"
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>

static FILE *g_file;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

bool log_open(const char *path) { return (g_file = fopen(path, "w")) != NULL; }

void log_close(void) {
    pthread_mutex_lock(&g_lock);
    if (g_file) fclose(g_file);
    g_file = NULL;
    pthread_mutex_unlock(&g_lock);
}

void log_line(char level, const char *tag, const char *fmt, ...) {
    pthread_mutex_lock(&g_lock);
    if (g_file) {
        va_list ap;
        va_start(ap, fmt);
        fprintf(g_file, "%c [%s] ", level, tag);
        vfprintf(g_file, fmt, ap);
        va_end(ap);
        fputc('\n', g_file);
        if (level != 'I') fflush(g_file);
    }
    pthread_mutex_unlock(&g_lock);
}
