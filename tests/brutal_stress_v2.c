#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "websc_http.h"
#include "websc_redirect.h"

static uint64_t rng = 0xD1B54A32D192ED03ULL;

static uint64_t rnd64(void) {
    uint64_t x = rng;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng = x;
    return x * 0x2545F4914F6CDD1DULL;
}

static size_t build_header_bomb(uint8_t *dst, size_t cap, size_t hdr_count, int conflicting_te) {
    size_t pos = 0;
    const char *start = "HTTP/1.1 302 Found\r\n";
    size_t slen = strlen(start);
    if (slen >= cap) return 0;
    memcpy(dst + pos, start, slen);
    pos += slen;

    for (size_t i = 0; i < hdr_count && pos + 64u < cap; i++) {
        int n = snprintf((char *)(dst + pos), cap - pos,
                         "X-Hdr-%zu: %016llx\r\n",
                         i, (unsigned long long)rnd64());
        if (n <= 0 || (size_t)n >= cap - pos) break;
        pos += (size_t)n;
    }

    const char *loc = "Location: http://[::ffff:127.0.0.1]:65535/%00%2e%2e/a\r\n";
    size_t llen = strlen(loc);
    if (pos + llen < cap) {
        memcpy(dst + pos, loc, llen);
        pos += llen;
    }

    if (conflicting_te) {
        const char *te = "Transfer-Encoding: chunked\r\nContent-Length: 999999999999\r\n";
        size_t tlen = strlen(te);
        if (pos + tlen < cap) {
            memcpy(dst + pos, te, tlen);
            pos += tlen;
        }
    }

    if (pos + 2u < cap) {
        dst[pos++] = '\r';
        dst[pos++] = '\n';
    }
    return pos;
}

static size_t build_fragmented_chunked(uint8_t *dst, size_t cap, size_t frag_sz) {
    static const char *parts[] = {
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n",
        "7FFFFFFF;ext=val\r\nabcdefg\r\n",
        "4\r\n1234\r\n",
        "0\r\nX-Trailer: ok\r\n\r\n"
    };
    size_t pos = 0;
    for (size_t p = 0; p < sizeof(parts) / sizeof(parts[0]); p++) {
        const char *s = parts[p];
        size_t slen = strlen(s);
        size_t off = 0;
        while (off < slen && pos + 8u < cap) {
            size_t step = frag_sz ? frag_sz : (1u + (size_t)(rnd64() % 7u));
            if (off + step > slen) step = slen - off;
            memcpy(dst + pos, s + off, step);
            pos += step;
            off += step;
            if ((rnd64() % 11u) == 0u && pos < cap) {
                dst[pos++] = 0x00;
            }
        }
    }
    return pos;
}

int main(void) {
    const size_t cap = 65536u;
    uint8_t *buf = (uint8_t *)malloc(cap);
    if (!buf) return 2;

    const size_t iters = 120000u;
    for (size_t i = 0; i < iters; i++) {
        size_t len = 0;
        if ((i % 3u) == 0u) {
            len = build_header_bomb(buf, cap, 64u + (size_t)(rnd64() % 256u), (int)(i & 1u));
        } else if ((i % 3u) == 1u) {
            len = build_fragmented_chunked(buf, cap, (i % 7u) + 1u);
        } else {
            len = 1u + (size_t)(rnd64() % 4096u);
            for (size_t k = 0; k < len; k++) {
                buf[k] = (uint8_t)(rnd64() & 0xFFu);
            }
        }

        WebscBuf raw;
        WebscResponse res;
        memset(&raw, 0, sizeof(raw));
        memset(&res, 0, sizeof(res));
        raw.data = (char *)buf;
        raw.len = len;
        raw.cap = len;

        size_t cap_limit = (size_t)(rnd64() % 128u);
        int rc = websc_parse_response(&raw, cap_limit, &res);
        if (rc == 0) {
            if (res.body.len > cap_limit) {
                fprintf(stderr, "V2_FAIL_CAP: len=%zu limit=%zu iter=%zu\n",
                        res.body.len, cap_limit, i);
                websc_response_free(&res);
                free(buf);
                return 3;
            }
            if (res.body.data && raw.data &&
                res.body.data >= raw.data && res.body.data < raw.data + raw.len) {
                fprintf(stderr, "V2_FAIL_ALIAS: body aliases raw input at iter=%zu\n", i);
                websc_response_free(&res);
                free(buf);
                return 4;
            }
        }
        websc_response_free(&res);
        websc_response_free(&res);
    }

    WebscTarget cur, next_out;
    WebscRedirectPolicy pol;
    memset(&cur, 0, sizeof(cur));
    snprintf(cur.host, sizeof(cur.host), "127.0.0.1");
    snprintf(cur.port, sizeof(cur.port), "8080");
    snprintf(cur.path, sizeof(cur.path), "/start");
    memset(&pol, 0, sizeof(pol));
    pol.max_redirects = 2;
    pol.allow_cross_host = 0;
    pol.allow_non_80_port = 0;

    static const char *chains[] = {
        "http://127.0.0.1:8080/next",
        "https://other.example/next",
        "http://[::1]:80/v6",
        "http://user%00@127.0.0.1:8080/x",
        "http://127.0.0.1:8080/a\\b?c=1#d"
    };

    for (size_t i = 0; i < 60000u; i++) {
        memset(&next_out, 0, sizeof(next_out));
        const char *loc = chains[i % (sizeof(chains) / sizeof(chains[0]))];
        (void)websc_parse_location(&cur, loc, &pol, &next_out);
    }

    free(buf);
    printf("BRUTAL_STRESS_V2_OK iters=%zu\n", iters);
    return 0;
}
