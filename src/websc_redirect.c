#include "websc_redirect.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int ascii_ieq_n(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) {
            return 0;
        }
    }
    return 1;
}

static int valid_host_char(unsigned char c) {
    return isalnum(c) || c == '-' || c == '.';
}

int websc_status_is_redirect(int status_code) {
    return status_code == 301 || status_code == 302 ||
           status_code == 307 || status_code == 308;
}

int websc_parse_location(const WebscTarget *current,
                         const char *location,
                         const WebscRedirectPolicy *policy,
                         WebscTarget *next_out) {
    if (!current || !location || !next_out) {
        return -1;
    }

    while (*location == ' ' || *location == '\t') {
        location++;
    }
    if (*location == '\0') {
        return -1;
    }

    /* رد کردن کنترل‌کاراکترها برای جلوگیری از CRLF / header injection */
    for (const char *p = location; *p != '\0'; p++) {
        if ((unsigned char)*p < 0x20u || *p == 0x7fu) {
            return -1;
        }
    }

    memset(next_out, 0, sizeof(*next_out));

    /* مسیر نسبی شروع‌شده با / (ولی نه // که scheme-relative است) */
    if (location[0] == '/' && location[1] != '/') {
        if (strlen(location) >= sizeof(next_out->path)) {
            return -1;
        }
        snprintf(next_out->host, sizeof(next_out->host), "%s", current->host);
        snprintf(next_out->port, sizeof(next_out->port), "%s", current->port);
        snprintf(next_out->path, sizeof(next_out->path), "%s", location);
        return 0;
    }

    /* فقط http:// مجاز است */
    const char prefix[] = "http://";
    size_t plen = sizeof(prefix) - 1;
    if (strlen(location) <= plen || !ascii_ieq_n(location, prefix, plen)) {
        return -1;
    }

    const char *authority = location + plen;
    const char *slash = strchr(authority, '/');
    size_t auth_len = slash ? (size_t)(slash - authority) : strlen(authority);
    if (auth_len == 0 || auth_len >= sizeof(next_out->host)) {
        return -1;
    }

    char auth[256];
    if (auth_len >= sizeof(auth)) {
        return -1;
    }
    memcpy(auth, authority, auth_len);
    auth[auth_len] = '\0';

    char *colon = strchr(auth, ':');
    if (colon) {
        *colon = '\0';
        const char *port_str = colon + 1;
        if (*port_str == '\0' || strlen(port_str) >= sizeof(next_out->port)) {
            return -1;
        }
        for (const char *q = port_str; *q != '\0'; q++) {
            if (!isdigit((unsigned char)*q)) {
                return -1;
            }
        }
        snprintf(next_out->port, sizeof(next_out->port), "%s", port_str);
    } else {
        snprintf(next_out->port, sizeof(next_out->port), "80");
    }

    if (auth[0] == '\0') {
        return -1;
    }
    for (const char *h = auth; *h != '\0'; h++) {
        if (!valid_host_char((unsigned char)*h)) {
            return -1;
        }
    }
    snprintf(next_out->host, sizeof(next_out->host), "%s", auth);

    if (slash) {
        if (strlen(slash) >= sizeof(next_out->path)) {
            return -1;
        }
        snprintf(next_out->path, sizeof(next_out->path), "%s", slash);
    } else {
        snprintf(next_out->path, sizeof(next_out->path), "/");
    }

    int allow_cross = policy ? policy->allow_cross_host : 0;
    int allow_port = policy ? policy->allow_non_80_port : 0;

    if (!allow_cross && strcmp(next_out->host, current->host) != 0) {
        return -1;
    }

    const char *cur_port = (current->port[0] != '\0') ? current->port : "80";
    if (!allow_port &&
        strcmp(next_out->port, "80") != 0 &&
        strcmp(next_out->port, cur_port) != 0) {
        return -1;
    }

    return 0;
}

int websc_fetch_follow_redirects(const WebscTarget *initial,
                                 size_t max_bytes,
                                 const WebscRetryPolicy *retry_policy,
                                 const WebscRedirectPolicy *redir_policy,
                                 WebscTarget *final_out,
                                 WebscBuf *raw_out,
                                 WebscResponse *resp_out,
                                 int *hops_used,
                                 int *total_attempts) {
    if (!initial || !raw_out || !resp_out) {
        return -1;
    }

    WebscRedirectPolicy def_pol = {
        .max_redirects = 5,
        .allow_cross_host = 0,
        .allow_non_80_port = 0
    };
    const WebscRedirectPolicy *pol = redir_policy ? redir_policy : &def_pol;
    int max_hops = (pol->max_redirects > 0) ? pol->max_redirects : 0;

    WebscTarget cur = *initial;
    int hops = 0;
    int attempts_sum = 0;

    while (1) {
        int attempts = 0;
        memset(raw_out, 0, sizeof(*raw_out));
        memset(resp_out, 0, sizeof(*resp_out));

        int rc = websc_fetch_parsed_retry(cur.host, cur.port, cur.path,
                                          max_bytes, retry_policy,
                                          raw_out, resp_out, &attempts);
        attempts_sum += attempts;
        if (total_attempts) {
            *total_attempts = attempts_sum;
        }
        if (hops_used) {
            *hops_used = hops;
        }
        if (rc != 0) {
            return -1;
        }

        if (!websc_status_is_redirect(resp_out->status_code)) {
            if (final_out) {
                *final_out = cur;
            }
            return 0;
        }

        if (hops >= max_hops) {
            return -1;
        }

        char loc[2048];
        if (websc_header_get(resp_out, "Location", loc, sizeof(loc)) != 0) {
            return -1;
        }

        WebscTarget next;
        if (websc_parse_location(&cur, loc, pol, &next) != 0) {
            return -1;
        }

        websc_response_free(resp_out);
        websc_buf_free(raw_out);

        cur = next;
        hops++;
    }
}
