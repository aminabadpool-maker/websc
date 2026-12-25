#define _GNU_SOURCE
#include "websc_http.h"

#include <ctype.h>
#include <errno.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

static int buf_reserve(WebscBuf *b, size_t extra, size_t max_bytes) {
    if (b->len > max_bytes || extra > max_bytes - b->len) {
        return -1;
    }
    size_t need = b->len + extra + 1;
    if (need <= b->cap) {
        return 0;
    }
    if (max_bytes < SIZE_MAX && need > max_bytes + 1) {
        return -1;
    }
    size_t next_cap = b->cap ? b->cap : 4096;
    if (next_cap > max_bytes + 1) {
        next_cap = max_bytes + 1;
    }
    while (next_cap < need) {
        if (next_cap > (SIZE_MAX - 1) / 2 || next_cap > (max_bytes + 1) / 2) {
            next_cap = max_bytes + 1;
            break;
        }
        next_cap *= 2;
    }
    if (next_cap < need) {
        return -1;
    }
    char *p = realloc(b->data, next_cap);
    if (!p) {
        return -1;
    }
    b->data = p;
    b->cap = next_cap;
    return 0;
}

static int buf_append(WebscBuf *b, const char *src, size_t n, size_t max_bytes) {
    if (buf_reserve(b, n, max_bytes) != 0) {
        return -1;
    }
    for (size_t i = 0; i < n; i++) {
        if (src[i] == '\0') {
            b->saw_nul = 1;
        }
    }
    if (n > 0) {
        memcpy(b->data + b->len, src, n);
        b->len += n;
    }
    b->data[b->len] = '\0';
    return 0;
}

static int ascii_strncasecmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        int diff = tolower(ca) - tolower(cb);
        if (diff != 0 || ca == '\0') {
            return diff;
        }
    }
    return 0;
}

static int parse_status_line(const char *hdr, size_t hdr_len, int *status_out) {
    const char *line_end = memmem(hdr, hdr_len, "\r\n", 2);
    size_t line_len = line_end ? (size_t)(line_end - hdr) : hdr_len;
    const char *sp1 = memchr(hdr, ' ', line_len);
    if (!sp1) {
        return -1;
    }
    const char *p = sp1 + 1;
    while (p < hdr + line_len && *p == ' ') {
        p++;
    }
    if (p + 3 > hdr + line_len || !isdigit((unsigned char)p[0]) ||
        !isdigit((unsigned char)p[1]) || !isdigit((unsigned char)p[2])) {
        return -1;
    }
    *status_out = (p[0] - '0') * 100 + (p[1] - '0') * 10 + (p[2] - '0');
    return 0;
}

static int headers_have_chunked(const char *hdr, size_t hdr_len) {
    const char *p = hdr;
    const char *end = hdr + hdr_len;
    while (p < end) {
        const char *eol = memmem(p, (size_t)(end - p), "\r\n", 2);
        size_t len = eol ? (size_t)(eol - p) : (size_t)(end - p);
        const char *te = "transfer-encoding:";
        size_t te_len = strlen(te);
        if (len > te_len && ascii_strncasecmp(p, te, te_len) == 0) {
            const char *val = p + te_len;
            size_t vlen = len - te_len;
            for (size_t i = 0; i + 7 <= vlen; i++) {
                if (ascii_strncasecmp(val + i, "chunked", 7) == 0) {
                    return 1;
                }
            }
        }
        if (!eol) {
            break;
        }
        p = eol + 2;
    }
    return 0;
}

static int decode_chunked(const char *src, size_t src_len, size_t max_bytes,
                          WebscBuf *out) {
    size_t pos = 0;
    for (;;) {
        const char *crlf = memmem(src + pos, src_len - pos, "\r\n", 2);
        if (!crlf) {
            return -1;
        }
        size_t line_len = (size_t)(crlf - (src + pos));
        char hex_buf[64];
        size_t copy_len = line_len;
        const char *semi = memchr(src + pos, ';', line_len);
        if (semi) {
            copy_len = (size_t)(semi - (src + pos));
        }
        while (copy_len > 0 &&
               (src[pos + copy_len - 1] == ' ' || src[pos + copy_len - 1] == '\t')) {
            copy_len--;
        }
        if (copy_len == 0 || copy_len >= sizeof(hex_buf)) {
            return -1;
        }
        memcpy(hex_buf, src + pos, copy_len);
        hex_buf[copy_len] = '\0';

        errno = 0;
        char *endptr = NULL;
        unsigned long long chunk_ull = strtoull(hex_buf, &endptr, 16);
        if (errno != 0 || endptr == hex_buf || *endptr != '\0') {
            return -1;
        }
        if (chunk_ull > (unsigned long long)SIZE_MAX) {
            return -1;
        }
        size_t chunk_len = (size_t)chunk_ull;
        pos = (size_t)(crlf - src) + 2;

        if (chunk_len == 0) {
            return 0;
        }
        if (src_len - pos < chunk_len + 2) {
            return -1;
        }
        if (buf_append(out, src + pos, chunk_len, max_bytes) != 0) {
            return -1;
        }
        pos += chunk_len;
        if (src[pos] != '\r' || src[pos + 1] != '\n') {
            return -1;
        }
        pos += 2;
    }
}

int websc_parse_response(const WebscBuf *raw, size_t max_body_bytes,
                         WebscResponse *out) {
    memset(out, 0, sizeof(*out));
    if (!raw || !raw->data || raw->len == 0) {
        return -1;
    }

    const char *sep = memmem(raw->data, raw->len, "\r\n\r\n", 4);
    if (!sep) {
        return -1;
    }
    size_t hdr_len = (size_t)(sep - raw->data);
    if (parse_status_line(raw->data, hdr_len, &out->status_code) != 0) {
        return -1;
    }
    if (buf_append(&out->headers, raw->data, hdr_len, hdr_len) != 0) {
        websc_response_free(out);
        return -1;
    }

    const char *body_src = sep + 4;
    size_t body_len = raw->len - (hdr_len + 4);
    out->is_chunked = headers_have_chunked(raw->data, hdr_len);

    if (out->is_chunked) {
        if (decode_chunked(body_src, body_len, max_body_bytes, &out->body) != 0) {
            websc_response_free(out);
            return -1;
        }
    } else {
        if (buf_append(&out->body, body_src, body_len, max_body_bytes) != 0) {
            websc_response_free(out);
            return -1;
        }
    }
    return 0;
}

void websc_response_free(WebscResponse *res) {
    if (!res) {
        return;
    }
    websc_buf_free(&res->headers);
    websc_buf_free(&res->body);
    res->status_code = 0;
    res->is_chunked = 0;
}

int websc_fetch_http(const char *host, const char *port, const char *path,
                     size_t max_bytes, WebscBuf *out) {
    memset(out, 0, sizeof(*out));
    if (!host || !port || !path || path[0] != '/' || max_bytes == 0) {
        return -1;
    }

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    struct addrinfo *res = NULL;
    if (getaddrinfo(host, port, &hints, &res) != 0 || !res) {
        return -1;
    }

    int fd = -1;
    for (struct addrinfo *rp = res; rp != NULL; rp = rp->ai_next) {
        fd = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (fd < 0) {
            continue;
        }
        if (connect(fd, rp->ai_addr, rp->ai_addrlen) == 0) {
            break;
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        return -1;
    }

    char req[1024];
    int nreq = snprintf(req, sizeof(req),
                        "GET %s HTTP/1.1\r\n"
                        "Host: %s\r\n"
                        "User-Agent: websc/0.2 (C11)\r\n"
                        "Connection: close\r\n\r\n",
                        path, host);
    if (nreq < 0 || (size_t)nreq >= sizeof(req)) {
        close(fd);
        return -1;
    }

    size_t sent = 0;
    while (sent < (size_t)nreq) {
        ssize_t w = send(fd, req + sent, (size_t)nreq - sent, 0);
        if (w <= 0) {
            close(fd);
            websc_buf_free(out);
            return -1;
        }
        sent += (size_t)w;
    }

    char tmp[4096];
    for (;;) {
        ssize_t r = recv(fd, tmp, sizeof(tmp), 0);
        if (r == 0) {
            break;
        }
        if (r < 0) {
            close(fd);
            websc_buf_free(out);
            return -1;
        }
        if (buf_append(out, tmp, (size_t)r, max_bytes) != 0) {
            close(fd);
            websc_buf_free(out);
            return -1;
        }
    }

    close(fd);
    return 0;
}

void websc_buf_free(WebscBuf *buf) {
    if (!buf) {
        return;
    }
    free(buf->data);
    buf->data = NULL;
    buf->len = 0;
    buf->cap = 0;
    buf->saw_nul = 0;
}
