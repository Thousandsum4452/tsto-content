#pragma once
// Plain HTTP downloads from the content server that the user's script names (script.h). POSIX sockets: the Vita's C
// library has them too.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    HTTP_OK,          // saved and checked
    HTTP_NOT_THERE,   // the server has no such file (403, 404, 410)
    HTTP_FAILED,      // network trouble, a damaged copy, a full memory card: worth another try
    HTTP_STOPPED,     // *stop was set
} HttpResult;

// The server, and the path on it that everything is under (it begins and ends with '/')
void http_set_server(const char *host, int port, const char *base);

// Called with every piece that arrives (bytes), from the downloading thread. May be NULL.
typedef void (*HttpProgress)(void *user, int64_t bytes);

// Fetches rel (the path under the base) into dest: written to dest + ".part", checked (length,
// Content-MD5 when the server sends it, a zip's end record) and renamed. On anything but HTTP_OK no
// .part is left and the progress already reported is taken back (a negative call).
HttpResult http_download(const char *rel, const char *dest, HttpProgress progress, void *user,
                         volatile int *stop, char *why, size_t nwhy);

// The quick check of a zip on the card: it ends with its end record. size (may be NULL): the file's size.
bool zip_file_ok(const char *path, uint64_t *size);
bool file_exists(const char *path);
