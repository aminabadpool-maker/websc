#include "websc_html.h"
#include "websc_http.h"
#include "websc_redirect.h"
#include "websc_retry.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_json_escaped(const char *s, size_t len) {
    putchar('"');
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
            case '"':  printf("\\\""); break;
            case '\\': printf("\\\\"); break;
            case '\n': printf("\\n"); break;
            case '\r': printf("\\r"); break;
            case '\t': printf("\\t"); break;
            default:
                if (c < 0x20u) {
                    printf("\\u%04x", (unsigned int)c);
                } else {
                    putchar((int)c);
                }
                break;
        }
    }
    putchar('"');
}

int main(int argc, char **argv) {
    int mode_raw = 0;
    int mode_text = 0;
    int mode_jsonl = 0;
    int retries = 2;
    int max_redirects = 5;
    int argi = 1;

    while (argi < argc && argv[argi][0] == '-') {
        if (strcmp(argv[argi], "--raw") == 0) {
            mode_raw = 1;
        } else if (strcmp(argv[argi], "--text") == 0) {
            mode_text = 1;
        } else if (strcmp(argv[argi], "--jsonl") == 0) {
            mode_jsonl = 1;
        } else if (strcmp(argv[argi], "--retries") == 0 && argi + 1 < argc) {
            retries = atoi(argv[++argi]);
            if (retries < 0) retries = 0;
        } else if (strcmp(argv[argi], "--max-redirects") == 0 && argi + 1 < argc) {
            max_redirects = atoi(argv[++argi]);
            if (max_redirects < 0) max_redirects = 0;
        } else {
            break;
        }
        argi++;
    }

    if (argc - argi < 3) {
        fprintf(stderr,
                "usage: %s [--raw|--text|--jsonl] [--retries N] [--max-redirects N] <host> <port> <path> [max_bytes]\n",
                argv[0]);
        return 2;
    }

    WebscTarget initial;
    memset(&initial, 0, sizeof(initial));
    snprintf(initial.host, sizeof(initial.host), "%s", argv[argi]);
    snprintf(initial.port, sizeof(initial.port), "%s", argv[argi + 1]);
    snprintf(initial.path, sizeof(initial.path), "%s", argv[argi + 2]);
    size_t max_bytes = (argc - argi >= 4) ? (size_t)strtoull(argv[argi + 3], NULL, 10) : (1024u * 1024u);

    WebscRetryPolicy retry_policy = {
        .max_retries = retries,
        .base_delay_ms = 250u,
        .max_delay_ms = 5000u
    };
    WebscRedirectPolicy redir_policy = {
        .max_redirects = max_redirects,
        .allow_cross_host = 0,
        .allow_non_80_port = 0
    };

    WebscTarget final_target = initial;
    WebscBuf raw;
    WebscResponse resp;
    int hops = 0;
    int attempts = 0;

    if (websc_fetch_follow_redirects(&initial, max_bytes, &retry_policy, &redir_policy,
                                     &final_target, &raw, &resp, &hops, &attempts) != 0) {
        fprintf(stderr, "fetch/parse failed after %d attempts (hops=%d)\n", attempts, hops);
        websc_response_free(&resp);
        websc_buf_free(&raw);
        return 1;
    }

    if (mode_raw) {
        printf("bytes=%zu nul=%d attempts=%d hops=%d\n", raw.len, raw.saw_nul, attempts, hops);
        fwrite(raw.data, 1, raw.len, stdout);
        websc_response_free(&resp);
        websc_buf_free(&raw);
        return 0;
    }

    if (mode_jsonl) {
        WebscExtracted ex;
        if (websc_extract_html(resp.body.data, resp.body.len, max_bytes, &ex) != 0) {
            fprintf(stderr, "extract failed\n");
            websc_response_free(&resp);
            websc_buf_free(&raw);
            return 1;
        }
        char retry_after[64];
        int has_ra = (websc_header_get(&resp, "Retry-After", retry_after, sizeof(retry_after)) == 0);

        printf("{\"host\":");
        print_json_escaped(final_target.host, strlen(final_target.host));
        printf(",\"path\":");
        print_json_escaped(final_target.path, strlen(final_target.path));
        printf(",\"status\":%d,\"attempts\":%d,\"hops\":%d,\"chunked\":%d,\"body_bytes\":%zu",
               resp.status_code, attempts, hops, resp.is_chunked, resp.body.len);
        if (has_ra) {
            printf(",\"retry_after\":");
            print_json_escaped(retry_after, strlen(retry_after));
        }
        printf(",\"title\":");
        print_json_escaped(ex.title.data ? ex.title.data : "", ex.title.len);
        printf(",\"links\":%zu,\"text\":", ex.link_count);
        print_json_escaped(ex.text.data ? ex.text.data : "", ex.text.len);
        printf("}\n");

        websc_extracted_free(&ex);
    } else if (mode_text) {
        WebscExtracted ex;
        if (websc_extract_html(resp.body.data, resp.body.len, max_bytes, &ex) != 0) {
            fprintf(stderr, "extract failed\n");
            websc_response_free(&resp);
            websc_buf_free(&raw);
            return 1;
        }
        printf("status=%d attempts=%d hops=%d title=%s links=%zu\n",
               resp.status_code, attempts, hops,
               ex.title.data ? ex.title.data : "",
               ex.link_count);
        if (ex.text.data) {
            printf("--- text ---\n%s\n", ex.text.data);
        }
        if (ex.links.data && ex.link_count > 0) {
            printf("--- links ---\n%s", ex.links.data);
        }
        websc_extracted_free(&ex);
    } else {
        fprintf(stderr, "status=%d attempts=%d hops=%d chunked=%d body_bytes=%zu nul=%d\n",
                resp.status_code, attempts, hops, resp.is_chunked, resp.body.len, resp.body.saw_nul);
        fwrite(resp.body.data, 1, resp.body.len, stdout);
        printf("\n");
    }

    websc_response_free(&resp);
    websc_buf_free(&raw);
    return 0;
}
