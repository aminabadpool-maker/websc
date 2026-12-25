#ifndef WEBSC_HTTP_H
#define WEBSC_HTTP_H

#include <stddef.h>

typedef struct {
    char *data;
    size_t len;
    size_t cap;
    int saw_nul;
} WebscBuf;

typedef struct {
    int status_code;
    int is_chunked;
    WebscBuf headers;
    WebscBuf body;
} WebscResponse;

int websc_fetch_http(const char *host, const char *port, const char *path,
                     size_t max_bytes, WebscBuf *out);
int websc_parse_response(const WebscBuf *raw, size_t max_body_bytes,
                         WebscResponse *out);
void websc_response_free(WebscResponse *res);
void websc_buf_free(WebscBuf *buf);

#endif
