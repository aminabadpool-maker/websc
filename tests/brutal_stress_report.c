#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "websc_http.h"
#include "websc_redirect.h"

static uint64_t rng = 0xA5A3564E27F8862DULL;

static uint64_t rnd64(void) {
    uint64_t x = rng;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng = x;
    return x * 0x2545F4914F6CDD1DULL;
}

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

int main(void) {
    const char *log_path = "build/brutal_report.jsonl";
    FILE *logf = fopen(log_path, "w");
    if (!logf) {
        perror("fopen log");
        return 2;
    }

    static const char base_chunked[] =
        "HTTP/1.1 200 OK\r\n"
        "Transfer-Encoding: chunked\r\n"
        "Content-Length: 999999999999999999\r\n"
        "\r\n"
        "FFFFFFFFFFFFFFFF;ext=1\r\nabcdef\r\n"
        "4\r\n0000\r\n0\r\n\r\n";

    static const char base_cl[] =
        "HTTP/1.1 302 Found\r\n"
        "Location: http://[::1]:99999/%00evil\r\n"
        "Content-Length: 18446744073709551615\r\n"
        "\r\n"
        "body";

    const size_t iters = 200000u;
    size_t cap_work = sizeof(base_chunked) + 4096u;
    uint8_t *work = (uint8_t *)malloc(cap_work);
    if (!work) {
        fclose(logf);
        return 2;
    }

    uint64_t ok_cnt = 0, err_cnt = 0, cap_hits = 0, alias_fails = 0, cap_fails = 0;
    double t0 = now_sec();

    for (size_t i = 0; i < iters; i++) {
        uint64_t seed_before = rng;
        const char *tpl = (i & 1u) ? base_chunked : base_cl;
        size_t len = strlen(tpl);
        memcpy(work, tpl, len);

        size_t muts = 1u + (size_t)(rnd64() % 12u);
        for (size_t m = 0; m < muts; m++) {
            size_t idx = (size_t)(rnd64() % len);
            uint64_t op = rnd64() % 4u;
            if (op == 0) work[idx] = 0x00;
            else if (op == 1) work[idx] = '\r';
            else if (op == 2) work[idx] = '\n';
            else work[idx] = (uint8_t)rnd64();
        }

        WebscBuf raw = { .data = (char *)work, .len = len, .cap = len };
        WebscResponse res;
        memset(&res, 0, sizeof(res));

        size_t cap_limit = (size_t)(rnd64() % 96u);
        int rc = websc_parse_response(&raw, cap_limit, &res);
        if (rc == 0) {
            ok_cnt++;
            if (res.body.len == cap_limit) cap_hits++;
            if (res.body.len > cap_limit) {
                cap_fails++;
                fprintf(logf,
                        "{\"type\":\"fail\",\"reason\":\"cap_exceeded\",\"iter\":%zu,\"seed\":\"0x%llx\",\"len\":%zu,\"limit\":%zu}\n",
                        i, (unsigned long long)seed_before, res.body.len, cap_limit);
            }
            if (res.body.data && res.body.data >= raw.data && res.body.data < raw.data + raw.len) {
                alias_fails++;
                fprintf(logf,
                        "{\"type\":\"fail\",\"reason\":\"alias\",\"iter\":%zu,\"seed\":\"0x%llx\"}\n",
                        i, (unsigned long long)seed_before);
            }
        } else {
            err_cnt++;
        }

        websc_response_free(&res);

        if ((i + 1u) % 50000u == 0u) {
            fprintf(logf,
                    "{\"type\":\"checkpoint\",\"iter\":%zu,\"ok\":%llu,\"err\":%llu,\"cap_hits\":%llu}\n",
                    i + 1u, (unsigned long long)ok_cnt, (unsigned long long)err_cnt,
                    (unsigned long long)cap_hits);
        }
    }

    WebscTarget cur, next_out;
    WebscRedirectPolicy pol;
    memset(&cur, 0, sizeof(cur));
    snprintf(cur.host, sizeof(cur.host), "edge.example");
    snprintf(cur.port, sizeof(cur.port), "80");
    snprintf(cur.path, sizeof(cur.path), "/");
    memset(&pol, 0, sizeof(pol));
    pol.max_redirects = 3;
    pol.allow_cross_host = 1;
    pol.allow_non_80_port = 1;

    static const char *locs[] = {
        "http://[::1]:99999/x",
        "https://evil.example/\\bypass",
        "http://user%00@host:80/a",
        "//proto-rel.example/b"
    };
    uint64_t loc_ok = 0, loc_err = 0;
    for (size_t i = 0; i < 40000u; i++) {
        memset(&next_out, 0, sizeof(next_out));
        int rc = websc_parse_location(&cur, locs[i % 4u], &pol, &next_out);
        if (rc == 0) loc_ok++;
        else loc_err++;
    }

    double elapsed = now_sec() - t0;
    fprintf(logf,
            "{\"type\":\"summary\",\"iters\":%zu,\"ok\":%llu,\"err\":%llu,\"cap_hits\":%llu,"
            "\"cap_fails\":%llu,\"alias_fails\":%llu,\"loc_ok\":%llu,\"loc_err\":%llu,\"sec\":%.3f}\n",
            iters, (unsigned long long)ok_cnt, (unsigned long long)err_cnt,
            (unsigned long long)cap_hits, (unsigned long long)cap_fails,
            (unsigned long long)alias_fails, (unsigned long long)loc_ok,
            (unsigned long long)loc_err, elapsed);
    fclose(logf);

    printf("REPORT_FILE=%s sec=%.3f ok=%llu err=%llu cap_hits=%llu loc_ok=%llu loc_err=%llu\n",
           log_path, elapsed, (unsigned long long)ok_cnt, (unsigned long long)err_cnt,
           (unsigned long long)cap_hits, (unsigned long long)loc_ok, (unsigned long long)loc_err);

    free(work);
    if (loc_ok != 0u || loc_err != 40000u) {
        fprintf(stderr, "BRUTAL_REPORT_FAIL loc_ok=%llu loc_err=%llu\n",
                (unsigned long long)loc_ok, (unsigned long long)loc_err);
        return 4;
    }
    if (cap_fails || alias_fails) {
        fprintf(stderr, "BRUTAL_REPORT_FAIL cap_fails=%llu alias_fails=%llu\n",
                (unsigned long long)cap_fails, (unsigned long long)alias_fails);
        return 3;
    }
    return 0;
}
