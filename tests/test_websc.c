#include "websc_html.h"
#include "websc_http.h"
#include "websc_retry.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void init_buf(WebscBuf *b, const void *src, size_t len) {
    memset(b, 0, sizeof(*b));
    b->data = malloc(len + 1);
    assert(b->data != NULL);
    if (len > 0) {
        memcpy(b->data, src, len);
        for (size_t i = 0; i < len; i++) {
            if (((const char *)src)[i] == '\0') {
                b->saw_nul = 1;
            }
        }
    }
    b->data[len] = '\0';
    b->len = len;
    b->cap = len + 1;
}

static void test_truncated_chunked(void) {
    const char raw_str[] =
        "HTTP/1.1 200 OK\r\n"
        "Transfer-Encoding: chunked\r\n"
        "\r\n"
        "5\r\nhello\r\n"
        "6\r\nworld\r\n";

    WebscBuf raw;
    init_buf(&raw, raw_str, sizeof(raw_str) - 1);

    WebscResponse resp;
    int rc = websc_parse_response(&raw, 65536, &resp);
    assert(rc != 0);

    websc_buf_free(&raw);
}

static void test_nul_byte_detection(void) {
    const char hdr[] =
        "HTTP/1.1 200 OK\r\n"
        "Content-Length: 11\r\n"
        "\r\n";
    const char body[] = "abc\0def\0ghi";
    size_t hdr_len = sizeof(hdr) - 1;
    size_t body_len = sizeof(body) - 1;

    char *wire = malloc(hdr_len + body_len);
    assert(wire != NULL);
    memcpy(wire, hdr, hdr_len);
    memcpy(wire + hdr_len, body, body_len);

    WebscBuf raw;
    init_buf(&raw, wire, hdr_len + body_len);
    free(wire);
    assert(raw.saw_nul == 1);

    WebscResponse resp;
    int rc = websc_parse_response(&raw, 65536, &resp);
    assert(rc == 0);
    assert(resp.status_code == 200);
    assert(resp.is_chunked == 0);
    assert(resp.body.len == body_len);
    assert(resp.body.saw_nul == 1);

    websc_response_free(&resp);
    websc_buf_free(&raw);
}

static void test_nested_html_and_chunked(void) {
    const char c1[] = "<html><head><title>Test &amp; Lab</title></head><body>";
    const char c2[] =
        "<style>body{color:red}</style><script>alert(1)</script>"
        "<div><h1>Main</h1><p>Go <a href='/x'>X</a> &amp; <a href=\"/y\">Y</a></p></div></body></html>";

    size_t n1 = sizeof(c1) - 1;
    size_t n2 = sizeof(c2) - 1;

    char wire[2048];
    int n = snprintf(wire, sizeof(wire),
                     "HTTP/1.1 200 OK\r\n"
                     "Transfer-Encoding: chunked\r\n"
                     "\r\n"
                     "%zx\r\n%s\r\n"
                     "%zx\r\n%s\r\n"
                     "0\r\n\r\n",
                     n1, c1, n2, c2);
    assert(n > 0 && (size_t)n < sizeof(wire));

    WebscBuf raw;
    init_buf(&raw, wire, (size_t)n);

    WebscResponse resp;
    assert(websc_parse_response(&raw, 65536, &resp) == 0);
    assert(resp.is_chunked == 1);
    assert(resp.status_code == 200);

    WebscExtracted ex;
    assert(websc_extract_html(resp.body.data, resp.body.len, 65536, &ex) == 0);
    assert(strcmp(ex.title.data, "Test & Lab") == 0);
    assert(ex.link_count == 2);
    assert(strstr(ex.text.data, "alert(1)") == NULL);
    assert(strstr(ex.text.data, "color:red") == NULL);
    assert(strstr(ex.text.data, "Main") != NULL);
    assert(strstr(ex.text.data, "Go X & Y") != NULL);
    assert(strcmp(ex.links.data, "/x\n/y\n") == 0);

    websc_extracted_free(&ex);
    websc_response_free(&resp);
    websc_buf_free(&raw);
}

static void test_retry_after_and_policy(void) {
    const char raw_str[] =
        "HTTP/1.1 429 Too Many Requests\r\n"
        "retry-after: 2\r\n"
        "Content-Length: 4\r\n"
        "\r\n"
        "wait";

    WebscBuf raw;
    init_buf(&raw, raw_str, sizeof(raw_str) - 1);

    WebscResponse resp;
    assert(websc_parse_response(&raw, 65536, &resp) == 0);
    assert(resp.status_code == 429);
    assert(websc_status_is_retryable(resp.status_code) == 1);
    assert(websc_status_is_retryable(404) == 0);

    char ra[32];
    assert(websc_header_get(&resp, "Retry-After", ra, sizeof(ra)) == 0);
    assert(strcmp(ra, "2") == 0);

    WebscRetryPolicy pol = { .max_retries = 3, .base_delay_ms = 200u, .max_delay_ms = 1500u };
    unsigned int d = websc_retry_delay_ms(&pol, &resp, 0);
    assert(d == 1500u);

    assert(websc_retry_delay_ms(&pol, NULL, 0) == 200u);
    assert(websc_retry_delay_ms(&pol, NULL, 1) == 400u);
    assert(websc_retry_delay_ms(&pol, NULL, 2) == 800u);
    assert(websc_retry_delay_ms(&pol, NULL, 3) == 1500u);

    websc_response_free(&resp);
    websc_buf_free(&raw);
}

int main(void) {
    test_truncated_chunked();
    test_nul_byte_detection();
    test_nested_html_and_chunked();
    test_retry_after_and_policy();
    printf("ALL TESTS PASSED (ASan/UBSan)\n");
    return 0;
}
