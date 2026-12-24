#pragma once
// A line for the log file. Each run writes it anew.
#include <stdbool.h>
bool log_open(const char *path);
void log_close(void);
void log_line(char level, const char *tag, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#define LOGD(tag, ...) ((void)0)
#define LOGI(tag, ...) log_line('I', tag, __VA_ARGS__)
#define LOGW(tag, ...) log_line('W', tag, __VA_ARGS__)
#define LOGE(tag, ...) log_line('E', tag, __VA_ARGS__)
