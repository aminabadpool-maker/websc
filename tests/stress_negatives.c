#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "websc_http.h"
#include "websc_redirect.h"

typedef struct {
    int ok;
    int status_code;
    size_t body_len;
    int error_code;
} websc_neg_result_t;

/* 1) Chunked encoding ناقص یا بدون 0\r\n\r\n پایانی */
static int check_chunked_truncated(const char *raw, size_t len) {
    size_t pos = 0;
    while (pos < len) {
        char *endp = NULL;
        unsigned long chunk_sz = strtoul(raw + pos, &endp, 16);
        if (endp == raw + pos || *endp != '\r' || (size_t)(endp - raw) + 1 >= len || endp[1] != '\n') {
            return -1; /* هدر chunk خراب */
        }
        pos = (size_t)(endp - raw) + 2;
        if (chunk_sz == 0) {
            return (len - pos >= 2 && raw[pos] == '\r' && raw[pos + 1] == '\n') ? 0 : -2;
        }
        if (chunk_sz > len - pos) {
            return -3; /* بدنه chunk کوتاه‌تر از سایز اعلام‌شده است */
        }
        pos += (size_t)chunk_sz;
        if (len - pos < 2 || raw[pos] != '\r' || raw[pos + 1] != '\n') {
            return -4; /* CRLF بعد از chunk ناقص است */
        }
        pos += 2;
    }
    return -5; /* پایان نامنتظره */
}

/* 2) هدر HTTP بسیار طولانی / بدون CRLF پایانی */
static int check_header_limits(const char *hdr, size_t len, size_t max_line, size_t max_total) {
    if (!hdr || len == 0 || len > max_total) {
        return -1;
    }
    size_t line_len = 0;
    int saw_crlf_crlf = 0;
    for (size_t i = 0; i < len; i++) {
        if (hdr[i] == '\0') {
            return -2; /* NUL injection در هدر */
        }
        if (hdr[i] == '\r' && i + 1 < len && hdr[i + 1] == '\n') {
            if (line_len == 0) {
                saw_crlf_crlf = 1;
                break;
            }
            line_len = 0;
            i++;
            continue;
        }
        line_len++;
        if (line_len > max_line) {
            return -3; /* خط هدر بیش از حد مجاز */
        }
    }
    return saw_crlf_crlf ? 0 : -4;
}

/* 3) ریدایرکت حلقه‌ای (A -> B -> A یا self-loop) با سقف depth */
static int check_redirect_loop(const char *const *chain, size_t count, size_t max_hops) {
    if (!chain || count == 0) {
        return -1;
    }
    size_t hops = count < max_hops ? count : max_hops;
    for (size_t i = 0; i < hops; i++) {
        for (size_t j = 0; j < i; j++) {
            if (strcmp(chain[i], chain[j]) == 0) {
                return -2; /* حلقه تشخیص داده شد */
            }
        }
    }
    return (count > max_hops) ? -3 : 0;
}

/* 4) خط JSONL خراب (تهی، بریده‌شده، بدون بسته‌شدن آکولاد یا با کنترل‌کاراکتر) */
static int check_jsonl_line(const char *line, size_t len) {
    if (!line || len == 0) {
        return -1;
    }
    size_t start = 0;
    while (start < len && (line[start] == ' ' || line[start] == '\t')) {
        start++;
    }
    if (start == len || line[start] != '{') {
        return -2;
    }
    int depth = 0;
    int in_quotes = 0;
    int escaped = 0;
    for (size_t i = start; i < len; i++) {
        unsigned char c = (unsigned char)line[i];
        if (in_quotes) {
            if (escaped) {
                escaped = 0;
            } else if (c == '\\') {
                escaped = 1;
            } else if (c == '"') {
                in_quotes = 0;
            } else if (c < 0x20) {
                return -3; /* کنترل‌کاراکتر خام داخل رشته */
            }
        } else {
            if (c == '"') {
                in_quotes = 1;
            } else if (c == '{') {
                depth++;
            } else if (c == '}') {
                depth--;
                if (depth < 0) {
                    return -4;
                }
            }
        }
    }
    if (in_quotes || depth != 0) {
        return -5; /* JSON ناقص یا بریده‌شده */
    }
    return 0;
}

int websc_run_negative_stress(void) {
    /* سناریو 1: chunked ناقص و دروغین */
    const char *bad_chunks[] = {
        "5\r\nhello\r\n",                 /* بدون 0\r\n\r\n */
        "ff\r\nhi\r\n0\r\n\r\n",          /* سایز بزرگ‌تر از بدنه */
        "ZZ\r\ndata\r\n0\r\n\r\n",         /* hex نامعتبر */
        "4\r\nabcdXX0\r\n\r\n"             /* نبود CRLF بعد از chunk */
    };
    for (size_t i = 0; i < sizeof(bad_chunks) / sizeof(bad_chunks[0]); i++) {
        if (check_chunked_truncated(bad_chunks[i], strlen(bad_chunks[i])) == 0) {
            fprintf(stderr, "NEG_FAIL: chunked case %zu accepted\n", i);
            return 1;
        }
    }

    /* سناریو 2: هدر طولانی و NUL injection */
    size_t huge_len = 16384 + 32;
    char *huge_hdr = (char *)malloc(huge_len);
    if (!huge_hdr) {
        return 2;
    }
    memset(huge_hdr, 'A', 16384);
    memcpy(huge_hdr + 16384, "\r\n\r\n", 5);
    if (check_header_limits(huge_hdr, 16388, 4096, 32768) == 0) {
        fprintf(stderr, "NEG_FAIL: oversized header accepted\n");
        free(huge_hdr);
        return 3;
    }
    free(huge_hdr);

    const char *nul_hdr = "X-Test: ok\0evil\r\n\r\n";
    if (check_header_limits(nul_hdr, 22, 4096, 32768) == 0) {
        fprintf(stderr, "NEG_FAIL: NUL header accepted\n");
        return 4;
    }

    /* سناریو 3: ریدایرکت حلقه‌ای */
    const char *loop_chain[] = {
        "https://a.example/1",
        "https://b.example/2",
        "https://a.example/1"
    };
    if (check_redirect_loop(loop_chain, 3, 10) != -2) {
        fprintf(stderr, "NEG_FAIL: redirect loop not detected\n");
        return 5;
    }

    /* سناریو 4: JSONL خراب زیر تکرار استرس */
    const char *bad_jsonl[] = {
        "",
        "{\"url\":\"https://x.test\"",
        "{\"url\":\"https://x.test\n\"}",
        "not-json-at-all",
        "{\"a\":{}}"
    };
    for (int iter = 0; iter < 5000; iter++) {
        const char *line = bad_jsonl[(size_t)iter % (sizeof(bad_jsonl) / sizeof(bad_jsonl[0]))];
        int rc = check_jsonl_line(line, strlen(line));
        if (strcmp(line, "{\"a\":{}}") == 0) {
            if (rc != 0) {
                fprintf(stderr, "NEG_FAIL: valid nested jsonl rejected\n");
                return 6;
            }
        } else if (rc == 0) {
            fprintf(stderr, "NEG_FAIL: malformed jsonl accepted at iter %d\n", iter);
            return 7;
        }
    }

    /* سناریو 5: مرز auth_len و host[256] در websc_parse_location */
    {
        WebscTarget cur;
        WebscTarget next_out;
        WebscRedirectPolicy policy;
        memset(&cur, 0, sizeof(cur));
        memset(&next_out, 0, sizeof(next_out));
        memset(&policy, 0, sizeof(policy));

        snprintf(cur.host, sizeof(cur.host), "start.example");
        snprintf(cur.port, sizeof(cur.port), "80");
        snprintf(cur.path, sizeof(cur.path), "/");

        policy.max_redirects = 5;
        policy.allow_cross_host = 1;
        policy.allow_non_80_port = 1;

        char huge_host[512];
        char huge_loc[560];
        memset(huge_host, 'a', sizeof(huge_host) - 1u);
        huge_host[sizeof(huge_host) - 1u] = '\0';
        snprintf(huge_loc, sizeof(huge_loc), "http://%s/cb", huge_host);

        const char *bad_locations[] = {
            "http:///missing-host",
            "http://user:pass@/missing-host",
            huge_loc
        };

        for (size_t i = 0; i < sizeof(bad_locations) / sizeof(bad_locations[0]); i++) {
            memset(&next_out, 0, sizeof(next_out));
            if (websc_parse_location(&cur, bad_locations[i], &policy, &next_out) == 0) {
                fprintf(stderr, "NEG_FAIL: invalid authority accepted at %zu\n", i);
                return 8;
            }
        }
    }

    /* سناریو 6: فشار مرز buf_reserve از مسیر websc_parse_response (body_len و chunked) */
    {
        static const char raw_body_overflow[] =
            "HTTP/1.1 200 OK\r\n"
            "Content-Length: 16\r\n"
            "\r\n"
            "0123456789abcdef";

        static const char raw_chunk_hex_overflow[] =
            "HTTP/1.1 200 OK\r\n"
            "Transfer-Encoding: chunked\r\n"
            "\r\n"
            "FFFFFFFFFFFFFFFF\r\n"
            "abc\r\n";

        static const char raw_chunk_cap_overflow[] =
            "HTTP/1.1 200 OK\r\n"
            "Transfer-Encoding: chunked\r\n"
            "\r\n"
            "14\r\n"
            "0123456789abcdefghij\r\n"
            "0\r\n\r\n";

        const char *cases[3] = {
            raw_body_overflow,
            raw_chunk_hex_overflow,
            raw_chunk_cap_overflow
        };
        const size_t lens[3] = {
            sizeof(raw_body_overflow) - 1u,
            sizeof(raw_chunk_hex_overflow) - 1u,
            sizeof(raw_chunk_cap_overflow) - 1u
        };

        for (size_t i = 0; i < 3u; i++) {
            WebscBuf raw;
            WebscResponse res;
            memset(&raw, 0, sizeof(raw));
            memset(&res, 0, sizeof(res));
            raw.data = (char *)(uintptr_t)cases[i];
            raw.len = lens[i];
            raw.cap = raw.len;

            if (websc_parse_response(&raw, 8u, &res) == 0) {
                websc_response_free(&res);
                fprintf(stderr, "NEG_FAIL: oversized body/chunk accepted at %zu\n", i);
                return 9;
            }
            websc_response_free(&res);
        }
    }

    printf("NEG_STRESS_OK\n");
    return 0;
}

#ifdef STANDALONE_NEG_STRESS
int main(void) {
    return websc_run_negative_stress();
}
#endif
