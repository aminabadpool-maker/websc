#ifndef WEBSC_RETRY_H
#define WEBSC_RETRY_H

#include "websc_http.h"
#include <stddef.h>

typedef struct {
    int max_retries;          /* تعداد تلاش مجدد بعد از تلاش اول */
    unsigned int base_delay_ms;
    unsigned int max_delay_ms;
} WebscRetryPolicy;

int websc_header_get(const WebscResponse *resp, const char *name,
                     char *out, size_t out_cap);
int websc_parse_retry_after_ms(const WebscResponse *resp,
                               unsigned int max_delay_ms,
                               unsigned int *out_ms);
int websc_status_is_retryable(int status_code);
unsigned int websc_retry_delay_ms(const WebscRetryPolicy *policy,
                                    const WebscResponse *resp,
                                    int attempt_idx);

int websc_fetch_parsed_retry(const char *host, const char *port, const char *path,
                             size_t max_bytes, const WebscRetryPolicy *policy,
                             WebscBuf *raw_out, WebscResponse *resp_out,
                             int *attempts_used);

#endif
