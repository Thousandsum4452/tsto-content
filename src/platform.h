#pragma once
// What the download needs from the system under it: the Vita (plat_vita.c) or a PC for the tests (tests/plat_host.c).
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

const char *plat_data_dir(void);          // the game's folder: "ux0:data/tsto-vita" (tests: $TSTO_DL_DIR)
uint64_t plat_ms(void);                   // monotonic milliseconds
void plat_sleep_ms(unsigned ms);
bool plat_disk_space(const char *path, uint64_t *total, uint64_t *avail);
// Starts the console's network the first time; false (why says) when it is not on Wi-Fi.
bool plat_net_ready(char *why, size_t n);
