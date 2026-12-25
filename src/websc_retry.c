#define _GNU_SOURCE
#include "websc_retry.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int ascii_ieq_n(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        if (tolower(ca) != tolower(cb)) {
            return 0;
        }
    }
    return 1;
}

static void sleep_ms(unsigned int ms) {
    if (ms == 0) {
        return;
    }
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000u);
    ts.tv_nsec = (long)((ms % 1000u) * 1000000u);
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
}

int websc_header_get(const WebscResponse *resp, const char *name,
                     char *out, size_t out_cap) {
    if (!resp || !resp->headers.data || !name || !out || out_cap == 0) {
        return -1;
    }
    size_t nlen = strlen(name);
    const char *p = resp->headers.data;
    const char *end = p + resp->headers.len;

    while (p < end) {
        const char *eol = memmem(p, (size_t)(end - p), "\r\n", 2);
        size_t line_len = eol ? (size_t)(eol - p) : (size_t)(end - p);

        if (line_len > nlen + 1 &&
            ascii_ieq_n(p, name, nlen) &&
            p[nlen] == ':') {
            const char *v = p + nlen + 1;
            const char *vend = p + line_len;
            while (v < vend && (*v == ' ' || *v == '\t')) {
                v++;
            }
            while (vend > v && (vend[-1] == ' ' || vend[-1] == '\t')) {
                vend--;
            }
            size_t vlen = (size_t)(vend - v);
            if (vlen >= out_cap) {
                vlen = out_cap - 1;
            }
            memcpy(out, v, vlen);
            out[vlen] = '\0';
            return 0;
        }

        if (!eol) {
            break;
        }
        p = eol + 2;
    }
    return -1;
}

int websc_parse_retry_after_ms(const WebscResponse *resp,
                               unsigned int max_delay_ms,
                               unsigned int *out_ms) {
    if (!resp || !out_ms) {
        return -1;
    }
    char val[128];
    if (websc_header_get(resp, "Retry-After", val, sizeof(val)) != 0) {
        return -1;
    }

    char *endptr = NULL;
    errno = 0;
    unsigned long sec = strtoul(val, &endptr, 10);
    if (errno != 0 || endptr == val || *endptr != '\0') {
        return -1;
    }

    unsigned long long ms_ull = (unsigned long long)sec * 1000ull;
    if (ms_ull > (unsigned long long)max_delay_ms) {
        ms_ull = (unsigned long long)max_delay_ms;
    }
    *out_ms = (unsigned int)ms_ull;
    return 0;
}

int websc_status_is_retryable(int status_code) {
    switch (status_code) {
        case 408:
        case 429:
        case 500:
        case 502:
        case 503:
        case 504:
            return 1;
        default:
            return 0;
    }
}

unsigned int websc_retry_delay_ms(const WebscRetryPolicy *policy,
                                    const WebscResponse *resp,
                                    int attempt_idx) {
    unsigned int max_d = (policy && policy->max_delay_ms > 0) ? policy->max_delay_ms : 10000u;
    unsigned int retry_after_ms = 0;
    if (resp && websc_parse_retry_after_ms(resp, max_d, &retry_after_ms) == 0) {
        return retry_after_ms;
    }

    unsigned int base = (policy && policy->base_delay_ms > 0) ? policy->base_delay_ms : 250u;
    unsigned long long delay = (unsigned long long)base;
    int shifts = (attempt_idx > 0) ? attempt_idx : 0;
    if (shifts > 20) {
        shifts = 20;
    }
    for (int i = 0; i < shifts; i++) {
        delay *= 2ull;
        if (delay >= (unsigned long long)max_d) {
            return max_d;
        }
    }
    return (unsigned int)delay;
}

int websc_fetch_parsed_retry(const char *host, const char *port, const char *path,
                             size_t max_bytes, const WebscRetryPolicy *policy,
                             WebscBuf *raw_out, WebscResponse *resp_out,
                             int *attempts_used) {
    WebscRetryPolicy def = { .max_retries = 2, .base_delay_ms = 250u, .max_delay_ms = 5000u };
    const WebscRetryPolicy *pol = policy ? policy : &def;

    int max_attempts = 1 + (pol->max_retries > 0 ? pol->max_retries : 0);
    for (int attempt = 0; attempt < max_attempts; attempt++) {
        if (attempts_used) {
            *attempts_used = attempt + 1;
        }

        memset(raw_out, 0, sizeof(*raw_out));
        memset(resp_out, 0, sizeof(*resp_out));

        int fetch_ok = (websc_fetch_http(host, port, path, max_bytes, raw_out) == 0);
        int parse_ok = fetch_ok && (websc_parse_response(raw_out, max_bytes, resp_out) == 0);

        if (parse_ok && !websc_status_is_retryable(resp_out->status_code)) {
            return 0;
        }

        if (attempt + 1 >= max_attempts) {
            return parse_ok ? 0 : -1;
        }

        unsigned int delay = websc_retry_delay_ms(pol, parse_ok ? resp_out : NULL, attempt);
        if (parse_ok) {
            websc_response_free(resp_out);
        }
        websc_buf_free(raw_out);
        sleep_ms(delay);
    }

    return -1;
}
