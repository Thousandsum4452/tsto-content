// The PS Vita.
#include "platform.h"
#include <psp2/appmgr.h>
#include <psp2/io/devctl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <stdio.h>
#include <string.h>

const char *plat_data_dir(void) { return "ux0:data/tsto-vita"; }
uint64_t plat_ms(void) { return sceKernelGetProcessTimeWide() / 1000; }
void plat_sleep_ms(unsigned ms) { sceKernelDelayThread(ms * 1000); }

// The app manager's answer first (asking the file system with devctl 0x3001 can give "0 MB free"), then devctl.
bool plat_disk_space(const char *path, uint64_t *total, uint64_t *avail) {
    char dev[8] = "ux0:";
    const char *colon = strchr(path, ':');
    if (colon && colon - path < 6) { memcpy(dev, path, (size_t)(colon - path + 1)); dev[colon - path + 1] = 0; }
    uint64_t max = 0, free_size = 0;
    if (sceAppMgrGetDevInfo(dev, &max, &free_size) >= 0 && max > 0) {
        *total = max;
        *avail = free_size;
        return true;
    }
    struct { SceOff max_size, free_size; SceSize cluster_size; void *unk; } info;
    memset(&info, 0, sizeof info);
    if (sceIoDevctl(dev, 0x3001, NULL, 0, &info, sizeof info) < 0 || info.max_size <= 0) return false;
    *total = (uint64_t)info.max_size;
    *avail = (uint64_t)info.free_size;
    return true;
}

// The Vita's C library starts the network (net module, sceNetInit, sceNetCtlInit) the first time a socket
// is used; calling its starter here lets us check Wi-Fi first.
extern int _vita_net_init(void);

bool plat_net_ready(char *why, size_t n) {
    int r = _vita_net_init();
    if (r < 0) { snprintf(why, n, "the network could not be started (%#x)", (unsigned)r); return false; }
    int state = 0;
    r = sceNetCtlInetGetState(&state);
    if (r < 0) { snprintf(why, n, "the network state is unknown (%#x)", (unsigned)r); return false; }
    if (state != SCE_NETCTL_STATE_CONNECTED) { snprintf(why, n, "the Vita is not connected to Wi-Fi"); return false; }
    return true;
}
