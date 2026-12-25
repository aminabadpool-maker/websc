#ifndef WEBSC_HTML_H
#define WEBSC_HTML_H

#include "websc_http.h"
#include <stddef.h>

typedef struct {
    WebscBuf title;
    WebscBuf text;
    WebscBuf links; /* هر لینک در یک خط */
    size_t link_count;
} WebscExtracted;

int websc_extract_html(const char *html, size_t html_len,
                       size_t max_out_bytes, WebscExtracted *out);
void websc_extracted_free(WebscExtracted *ex);

#endif
