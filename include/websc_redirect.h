#ifndef WEBSC_REDIRECT_H
#define WEBSC_REDIRECT_H

#include "websc_http.h"
#include "websc_retry.h"
#include <stddef.h>

typedef struct {
    int max_redirects;        /* حداکثر تعداد hop مجاز */
    int allow_cross_host;     /* ۰ = فقط همان هاست، ۱ = هاست جدید هم مجاز */
    int allow_non_80_port;    /* ۰ = فقط پورت ۸۰ یا پورت فعلی */
} WebscRedirectPolicy;

typedef struct {
    char host[256];
    char port[16];
    char path[2048];
} WebscTarget;

int websc_status_is_redirect(int status_code);
int websc_parse_location(const WebscTarget *current,
                         const char *location,
                         const WebscRedirectPolicy *policy,
                         WebscTarget *next_out);

int websc_fetch_follow_redirects(const WebscTarget *initial,
                                 size_t max_bytes,
                                 const WebscRetryPolicy *retry_policy,
                                 const WebscRedirectPolicy *redir_policy,
                                 WebscTarget *final_out,
                                 WebscBuf *raw_out,
                                 WebscResponse *resp_out,
                                 int *hops_used,
                                 int *total_attempts);

#endif
