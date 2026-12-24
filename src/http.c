// See http.h.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "http.h"
#include "md5.h"
#include "platform.h"
#include "zip.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define CONNECT_TIMEOUT_MS 15000
#define HEADER_TIMEOUT_MS 30000
#define BODY_TIMEOUT_MS 60000

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_host[128], g_base[200] = "/";
static int g_port = 80;
static uint32_t g_ip;                   // network order, looked up once in a while
static uint64_t g_ip_until;

void http_set_server(const char *host, int port, const char *base) {
    pthread_mutex_lock(&g_lock);
    snprintf(g_host, sizeof g_host, "%s", host);
    snprintf(g_base, sizeof g_base, "%s", base);
    g_port = port;
    g_ip = 0;
    pthread_mutex_unlock(&g_lock);
}

bool file_exists(const char *path) { struct stat st; return stat(path, &st) == 0 && S_ISREG(st.st_mode); }

// ---- the zip check ---------------------------------------------------------------------------------------
static bool find_end_record(const unsigned char *b, size_t n) {
    if (n < 22) return false;
    for (size_t i = n - 22 + 1; i-- > 0;) {
        if (b[i] == 'P' && b[i + 1] == 'K' && b[i + 2] == 5 && b[i + 3] == 6) {
            size_t comment = (size_t)b[i + 20] | (size_t)b[i + 21] << 8;
            if (i + 22 + comment == n) return true;
        }
    }
    return false;
}

bool zip_file_ok(const char *path, uint64_t *size) {
    if (size) *size = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = false;
    if (fseek(f, 0, SEEK_END) == 0) {
        long n = ftell(f);
        if (size && n > 0) *size = (uint64_t)n;
        size_t most = n < 0 ? 0 : (size_t)n < 22 + 65535 ? (size_t)n : 22 + 65535;
        size_t tail = most < 1024 ? most : 1024;
        unsigned char *b = most >= 22 ? malloc(most) : NULL;
        while (b) {
            if (fseek(f, n - (long)tail, SEEK_SET) != 0 || fread(b, 1, tail, f) != tail) break;
            if ((ok = find_end_record(b, tail)) || tail == most) break;
            tail = most;
        }
        free(b);
    }
    fclose(f);
    return ok;
}

// ---- the connection ----------------------------------------------------------------------------------------
static int set_nonblock(int s, bool on) {
    int fl = fcntl(s, F_GETFL, 0);
    if (fl < 0) return -1;
    return fcntl(s, F_SETFL, on ? (fl | O_NONBLOCK) : (fl & ~O_NONBLOCK));
}

// The Vita's name lookup keeps its answer in one static place: one thread at a time, and the answer kept
static bool lookup(const char *host, struct in_addr *out, char *why, size_t nwhy) {
    if (inet_pton(AF_INET, host, out) == 1) return true;
    if (g_ip && plat_ms() < g_ip_until) { out->s_addr = g_ip; return true; }
    struct hostent *h = gethostbyname(host);
    if (!h || h->h_addrtype != AF_INET || !h->h_addr_list || !h->h_addr_list[0]) {
        snprintf(why, nwhy, "could not look up %s (no internet?)", host);
        return false;
    }
    memcpy(&out->s_addr, h->h_addr_list[0], 4);
    g_ip = out->s_addr;
    g_ip_until = plat_ms() + 10 * 60 * 1000;
    return true;
}

static int tcp_connect(const char *host, int port, char *why, size_t nwhy) {
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    pthread_mutex_lock(&g_lock);
    bool found = lookup(host, &sa.sin_addr, why, nwhy);
    pthread_mutex_unlock(&g_lock);
    if (!found) return -1;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) { snprintf(why, nwhy, "no socket (error %d)", errno); return -1; }
    if (set_nonblock(s, true) == 0) {           // a host that never answers costs the timeout, not minutes
        if (connect(s, (struct sockaddr *)&sa, sizeof sa) == 0) { set_nonblock(s, false); return s; }
        int e = errno;
        if (e != EINPROGRESS && e != EWOULDBLOCK && e != EAGAIN && e != EALREADY) {
            close(s);
            snprintf(why, nwhy, "could not connect to %s (error %d)", host, e);
            return -1;
        }
        struct pollfd p = { s, POLLOUT, 0 };
        int k = poll(&p, 1, CONNECT_TIMEOUT_MS);
        if (k == 0) { close(s); snprintf(why, nwhy, "%s did not answer", host); return -1; }
        if (k > 0) {
            int err = 0;
            socklen_t len = sizeof err;
            if (getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &len) != 0) err = errno;
            if (err) { close(s); snprintf(why, nwhy, "could not connect to %s (error %d)", host, err); return -1; }
            set_nonblock(s, false);
            return s;
        }
        close(s);                                // poll could not wait on it: the plain way
        s = socket(AF_INET, SOCK_STREAM, 0);
        if (s < 0) { snprintf(why, nwhy, "no socket (error %d)", errno); return -1; }
    }
    if (connect(s, (struct sockaddr *)&sa, sizeof sa) != 0) {
        int e = errno;
        close(s);
        snprintf(why, nwhy, "could not connect to %s (error %d)", host, e);
        return -1;
    }
    return s;
}

static int recv_some(int s, void *buf, size_t n, int timeout_ms) {
    for (;;) {
        struct pollfd p = { s, POLLIN, 0 };
        if (poll(&p, 1, timeout_ms) <= 0) return -1;
        ssize_t k = recv(s, buf, n, 0);
        if (k < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        return (int)k;
    }
}

static int send_all(int s, const void *buf, size_t n) {
    const char *p = buf;
    while (n) {
        struct pollfd pf = { s, POLLOUT, 0 };
        if (poll(&pf, 1, HEADER_TIMEOUT_MS) <= 0) return -1;
        ssize_t k = send(s, p, n, MSG_NOSIGNAL);
        if (k < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        if (k <= 0) return -1;
        p += k;
        n -= (size_t)k;
    }
    return 0;
}

static const char *header(const char *head, const char *name, char *out, size_t n) {
    size_t nl = strlen(name);
    for (const char *line = strstr(head, "\r\n"); line; line = strstr(line + 2, "\r\n")) {
        const char *h = line + 2;
        if (!strncasecmp(h, name, nl) && h[nl] == ':') {
            const char *v = h + nl + 1;
            while (*v == ' ' || *v == '\t') v++;
            const char *e = strstr(v, "\r\n");
            size_t len = e ? (size_t)(e - v) : strlen(v);
            if (len >= n) len = n - 1;
            memcpy(out, v, len);
            out[len] = 0;
            return out;
        }
    }
    return NULL;
}

// ---- one download ------------------------------------------------------------------------------------------
typedef struct {
    int sock;
    uint8_t *in;                 // received, not used yet
    size_t in_pos, in_len;
    volatile int *stop;
} Conn;

static int body_recv(Conn *c, void *buf, size_t n) {
    if (c->in_pos < c->in_len) {
        size_t k = c->in_len - c->in_pos < n ? c->in_len - c->in_pos : n;
        memcpy(buf, c->in + c->in_pos, k);
        c->in_pos += k;
        return (int)k;
    }
    // in short waits, so a stop is noticed
    for (int waited = 0; waited < BODY_TIMEOUT_MS; waited += 1000) {
        if (c->stop && *c->stop) return -2;
        struct pollfd p = { c->sock, POLLIN, 0 };
        int r = poll(&p, 1, 1000);
        if (r < 0) return -1;
        if (r == 0) continue;
        ssize_t k = recv(c->sock, buf, n, 0);
        if (k < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        return (int)k;
    }
    return -1;
}

static bool body_line(Conn *c, char *line, size_t n) {
    size_t k = 0;
    for (;;) {
        char ch;
        if (body_recv(c, &ch, 1) != 1) return false;
        if (ch == '\n') break;
        if (ch != '\r' && k + 1 < n) line[k++] = ch;
    }
    line[k] = 0;
    return true;
}

HttpResult http_download(const char *rel, const char *dest, HttpProgress progress, void *user,
                         volatile int *stop, char *why, size_t nwhy) {
    why[0] = 0;
    char host[128], base[200];
    int port;
    pthread_mutex_lock(&g_lock);
    snprintf(host, sizeof host, "%s", g_host);
    snprintf(base, sizeof base, "%s", g_base);
    port = g_port;
    pthread_mutex_unlock(&g_lock);

    Conn c = { -1, NULL, 0, 0, stop };
    c.sock = tcp_connect(host, port, why, nwhy);
    if (c.sock < 0) {
        pthread_mutex_lock(&g_lock);
        g_ip = 0;                                  // look the name up again next time
        pthread_mutex_unlock(&g_lock);
        return HTTP_FAILED;
    }
    char path[768], req[1400], host_hdr[160];
    size_t o = 0;
    for (const char *p = rel; *p && o + 4 < sizeof path; p++) {
        unsigned char ch = (unsigned char)*p;
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || strchr("-_./~", ch)) path[o++] = (char)ch;
        else o += (size_t)snprintf(path + o, sizeof path - o, "%%%02X", ch);
    }
    path[o] = 0;
    if (port == 80) snprintf(host_hdr, sizeof host_hdr, "%s", host);
    else snprintf(host_hdr, sizeof host_hdr, "%s:%d", host, port);
    int rn = snprintf(req, sizeof req, "GET %s%s HTTP/1.1\r\nHost: %s\r\nUser-Agent: Mozilla/5.0\r\nAccept: */*\r\n"
                      "Accept-Encoding: identity\r\nConnection: close\r\n\r\n", base, path, host_hdr);

    HttpResult res = HTTP_FAILED;
    char *head = malloc(16384);
    c.in = malloc(16384);
    uint8_t *buf = malloc(65536);
    char part[600];
    snprintf(part, sizeof part, "%s.part", dest);
    FILE *out = NULL;
    int64_t reported = 0;
    if (!head || !c.in || !buf) { snprintf(why, nwhy, "out of memory"); goto done; }
    if (send_all(c.sock, req, (size_t)rn) != 0) { snprintf(why, nwhy, "the server did not take the request"); goto done; }

    // the answer's head
    size_t hn = 0;
    char *end = NULL;
    while (!end) {
        if (hn + 1 >= 16384) { snprintf(why, nwhy, "the server's answer is not HTTP"); goto done; }
        int k = recv_some(c.sock, head + hn, 16383 - hn, HEADER_TIMEOUT_MS);
        if (k <= 0) { snprintf(why, nwhy, "the server did not answer in time"); goto done; }
        hn += (size_t)k;
        head[hn] = 0;
        end = strstr(head, "\r\n\r\n");
    }
    size_t hl = (size_t)(end + 4 - head);
    c.in_len = hn - hl;
    memcpy(c.in, head + hl, c.in_len);
    *end = 0;
    int status = 0;
    sscanf(head, "HTTP/%*s %d", &status);
    if (status == 404 || status == 403 || status == 410) {
        snprintf(why, nwhy, "not on the server (%d)", status);
        res = HTTP_NOT_THERE;
        goto done;
    }
    char to[160];
    if (status >= 300 && status < 400 && header(head, "Location", to, sizeof to)) {
        snprintf(why, nwhy, "the server sends us on to %.100s", to);
        goto done;
    }
    if (status != 200) { snprintf(why, nwhy, "the server answered %d", status); goto done; }
    char v[128];
    bool chunked = header(head, "Transfer-Encoding", v, sizeof v) && strstr(v, "chunked");
    uint64_t length = UINT64_MAX;
    if (!chunked && header(head, "Content-Length", v, sizeof v)) length = strtoull(v, NULL, 10);
    uint8_t want[16];
    bool have_md5 = header(head, "Content-MD5", v, sizeof v) && base64_decode(v, want, sizeof want) == 16;

    mkdirs_for(part);
    out = fopen(part, "wb");
    if (!out) { snprintf(why, nwhy, "could not write %s", part); goto done; }
    Md5 md5;
    md5_init(&md5);
    uint64_t got = 0, chunk_left = 0;
    bool finished = false;
    while (!finished) {
        size_t want_n = 65536;
        if (chunked) {
            if (!chunk_left) {
                char line[64];
                if (!body_line(&c, line, sizeof line)) { snprintf(why, nwhy, "the download stalled"); goto done; }
                if (!line[0] && !body_line(&c, line, sizeof line)) { snprintf(why, nwhy, "the download stalled"); goto done; }
                chunk_left = strtoull(line, NULL, 16);
                if (!chunk_left) { while (body_line(&c, line, sizeof line) && line[0]) {} finished = true; break; }
            }
            if (want_n > chunk_left) want_n = (size_t)chunk_left;
        } else if (length != UINT64_MAX) {
            if (got >= length) break;
            if (want_n > length - got) want_n = (size_t)(length - got);
        }
        int k = body_recv(&c, buf, want_n);
        if (k == -2) { res = HTTP_STOPPED; snprintf(why, nwhy, "stopped"); goto done; }
        if (k == 0 && !chunked && length == UINT64_MAX) break;                 // the end is the closed connection
        if (k <= 0) { snprintf(why, nwhy, k == 0 ? "the connection closed early" : "the download stalled"); goto done; }
        if (fwrite(buf, 1, (size_t)k, out) != (size_t)k) { snprintf(why, nwhy, "writing to the memory card failed (full?)"); goto done; }
        md5_update(&md5, buf, (size_t)k);
        got += (uint64_t)k;
        if (chunked) chunk_left -= (uint64_t)k;
        if (progress) { progress(user, k); reported += k; }
    }
    if (fclose(out) != 0) { out = NULL; snprintf(why, nwhy, "writing to the memory card failed (full?)"); goto done; }
    out = NULL;
    uint8_t d[16];
    md5_final(&md5, d);
    if (have_md5 && memcmp(d, want, 16)) { snprintf(why, nwhy, "damaged on the way (MD5 differs)"); goto done; }
    size_t dl = strlen(dest);
    if (dl > 4 && !strcasecmp(dest + dl - 4, ".zip") && !zip_file_ok(part, NULL)) { snprintf(why, nwhy, "not a whole zip"); goto done; }
    remove(dest);
    if (rename(part, dest) != 0) { snprintf(why, nwhy, "could not rename %s", part); goto done; }
    res = HTTP_OK;

done:
    if (out) fclose(out);
    if (res != HTTP_OK) {
        remove(part);
        if (progress && reported) progress(user, -reported);
    }
    if (c.sock >= 0) close(c.sock);
    free(head);
    free(c.in);
    free(buf);
    return res;
}
