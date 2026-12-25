#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "websc_http.h"
#include "websc_redirect.h"

static uint64_t rng_state = 0x9e3779b97f4a7c15ULL;

static uint64_t xorshift64(void) {
    uint64_t x = rng_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng_state = x;
    return x * 0x2545F4914F6CDD1DULL;
}

static void mutate_buf(uint8_t *buf, size_t len) {
    size_t mutations = 1u + (size_t)(xorshift64() % 16u);
    for (size_t m = 0; m < mutations && len > 0; m++) {
        size_t idx = (size_t)(xorshift64() % len);
        uint64_t op = xorshift64() % 5u;
        if (op == 0) buf[idx] = 0x00;
        else if (op == 1) buf[idx] = '\r';
        else if (op == 2) buf[idx] = '\n';
        else if (op == 3) buf[idx] = (uint8_t)xorshift64();
        else buf[idx] ^= 0xFFu;
    }
}

int main(void) {
    static const char base_chunked[] =
        "HTTP/1.1 200 OK\r\n"
        "Transfer-Encoding: chunked\r\n"
        "X-Test: aaaaaaaaaaaaaaaa\r\n"
        "\r\n"
        "10\r\n0123456789abcdef\r\n"
        "FFFFFFFFFFFFFFFF\r\nxyz\r\n"
        "0\r\n\r\n";

    static const char base_cl[] =
        "HTTP/1.1 200 OK\r\n"
        "Content-Length: 18446744073709551615\r\n"
        "\r\n"
        "payload";

    const size_t iters = 250000u;
    uint8_t *work = (uint8_t *)malloc(sizeof(base_chunked) + 4096u);
    if (!work) return 2;

    for (size_t i = 0; i < iters; i++) {
        const char *tpl = (i & 1u) ? base_chunked : base_cl;
        size_t tpl_len = strlen(tpl);
        memcpy(work, tpl, tpl_len);

        if ((i % 7u) != 0u) {
            mutate_buf(work, tpl_len);
        }

        WebscBuf raw;
        WebscResponse res;
        memset(&raw, 0, sizeof(raw));
        memset(&res, 0, sizeof(res));
        raw.data = (char *)work;
        raw.len = (i % 19u == 0u) ? (tpl_len > 4u ? tpl_len - 4u : tpl_len) : tpl_len;
        raw.cap = raw.len;

        size_t cap_limit = (size_t)(xorshift64() % 64u);
        int rc = websc_parse_response(&raw, cap_limit, &res);
        if (rc == 0) {
            if (res.body.len > cap_limit) {
                fprintf(stderr, "BRUTAL_FAIL: body.len=%zu > cap_limit=%zu at iter=%zu\n",
                        res.body.len, cap_limit, i);
                websc_response_free(&res);
                free(work);
                return 3;
            }
        }
        websc_response_free(&res);
        websc_response_free(&res);
    }

    WebscTarget cur, next_out;
    WebscRedirectPolicy pol;
    memset(&cur, 0, sizeof(cur));
    snprintf(cur.host, sizeof(cur.host), "edge.example");
    snprintf(cur.port, sizeof(cur.port), "80");
    snprintf(cur.path, sizeof(cur.path), "/");
    memset(&pol, 0, sizeof(pol));
    pol.max_redirects = 5;
    pol.allow_cross_host = 1;
    pol.allow_non_80_port = 1;

    static const char *evil_locs[] = {
        "http://[::1]:99999/x",
        "http://user@host:abc/p",
        "https://evil.example/\\bypass",
        "http://\x01\x02/null",
        "//protocol-relative.example/a"
    };

    char dyn_loc[2048];
    for (size_t i = 0; i < 50000u; i++) {
        memset(&next_out, 0, sizeof(next_out));
        if (i < (sizeof(evil_locs) / sizeof(evil_locs[0]))) {
            (void)websc_parse_location(&cur, evil_locs[i], &pol, &next_out);
        } else {
            size_t hlen = 1u + (size_t)(xorshift64() % 600u);
            if (hlen >= sizeof(dyn_loc) - 32u) hlen = sizeof(dyn_loc) - 33u;
            memcpy(dyn_loc, "http://", 7u);
            for (size_t k = 0; k < hlen; k++) {
                dyn_loc[7u + k] = (char)('a' + (xorshift64() % 26u));
            }
            memcpy(dyn_loc + 7u + hlen, "/cb", 4u);
            (void)websc_parse_location(&cur, dyn_loc, &pol, &next_out);
        }
    }

    free(work);
    printf("BRUTAL_STRESS_OK iters=%zu\n", iters);
    return 0;
}
