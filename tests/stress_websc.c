#include "websc_html.h"
#include "websc_redirect.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void stress_locations(void) {
    WebscTarget cur = { .host = "example.com", .port = "80", .path = "/start" };
    WebscRedirectPolicy strict_pol = {
        .max_redirects = 5,
        .allow_cross_host = 0,
        .allow_non_80_port = 0
    };
    WebscRedirectPolicy open_pol = {
        .max_redirects = 5,
        .allow_cross_host = 1,
        .allow_non_80_port = 1
    };
    WebscTarget next;

    /* موارد باید رد شوند */
    assert(websc_parse_location(&cur, "https://example.com/a", &strict_pol, &next) != 0);
    assert(websc_parse_location(&cur, "//evil.com/steal", &open_pol, &next) != 0);
    assert(websc_parse_location(&cur, "/ok\r\nSet-Cookie: x=1", &strict_pol, &next) != 0);
    assert(websc_parse_location(&cur, "http://other.com/a", &strict_pol, &next) != 0);
    assert(websc_parse_location(&cur, "http://example.com:8080/a", &strict_pol, &next) != 0);

    /* موارد باید قبول شوند */
    assert(websc_parse_location(&cur, "/next", &strict_pol, &next) == 0);
    assert(strcmp(next.host, "example.com") == 0);
    assert(strcmp(next.path, "/next") == 0);

    assert(websc_parse_location(&cur, "HTTP://OTHER.COM:8080/p", &open_pol, &next) == 0);
    assert(strcmp(next.port, "8080") == 0);

    /* سرریز طول path و host */
    char huge_loc[4096];
    memset(huge_loc, 'a', sizeof(huge_loc) - 1);
    huge_loc[0] = '/';
    huge_loc[sizeof(huge_loc) - 1] = '\0';
    assert(websc_parse_location(&cur, huge_loc, &strict_pol, &next) != 0);

    /* فازی تصادفیِ سبک روی Location */
    unsigned int seed = 0x5eed1234u;
    for (int i = 0; i < 50000; i++) {
        char buf[512];
        int len = (int)(seed % 480u) + 1;
        for (int j = 0; j < len; j++) {
            seed = seed * 1664525u + 1013904223u;
            buf[j] = (char)(seed & 0xffu);
        }
        buf[len] = '\0';
        (void)websc_parse_location(&cur, buf, (i % 2) ? &open_pol : &strict_pol, &next);
    }
}

static void stress_html_extractor(void) {
    /* HTML بزرگ با script/style بازمانده، NUL و هزاران لینک */
    size_t cap = 2u * 1024u * 1024u + 4096u;
    char *html = malloc(cap);
    assert(html != NULL);

    size_t pos = 0;
    pos += (size_t)snprintf(html + pos, cap - pos,
                            "<html><head><title>Stress%cTitle</title><style>", '\0');
    for (int i = 0; i < 4000 && pos + 32 < cap; i++) {
        pos += (size_t)snprintf(html + pos, cap - pos, ".c%d{color:red;}", i);
    }
    pos += (size_t)snprintf(html + pos, cap - pos, "<body><script>var x=1;");
    for (int i = 0; i < 8000 && pos + 32 < cap; i++) {
        pos += (size_t)snprintf(html + pos, cap - pos, "<a href=\"/l%d\">L</a>", i);
    }

    size_t budgets[] = {0, 1, 16, 256, 4096, 65536, 1024u * 1024u};
    for (size_t b = 0; b < sizeof(budgets) / sizeof(budgets[0]); b++) {
        WebscExtracted ex;
        memset(&ex, 0, sizeof(ex));
        int rc = websc_extract_html(html, pos, budgets[b], &ex);
        (void)rc;
        websc_extracted_free(&ex);
    }
    free(html);
}

int main(void) {
    stress_locations();
    stress_html_extractor();
    printf("STRESS OK\n");
    return 0;
}
