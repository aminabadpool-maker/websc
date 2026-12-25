#include "websc_html.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int ext_reserve(WebscBuf *b, size_t extra, size_t max_bytes) {
    if (b->len > max_bytes || extra > max_bytes - b->len) {
        return -1;
    }
    size_t need = b->len + extra + 1;
    if (need <= b->cap) {
        return 0;
    }
    size_t next_cap = b->cap ? b->cap : 1024;
    while (next_cap < need) {
        if (next_cap > (max_bytes + 1) / 2) {
            next_cap = max_bytes + 1;
            break;
        }
        next_cap *= 2;
    }
    char *p = realloc(b->data, next_cap);
    if (!p) {
        return -1;
    }
    b->data = p;
    b->cap = next_cap;
    return 0;
}

static int ext_push_byte(WebscBuf *b, char c, size_t max_bytes) {
    if (ext_reserve(b, 1, max_bytes) != 0) {
        return -1;
    }
    b->data[b->len++] = c;
    b->data[b->len] = '\0';
    return 0;
}

static int ext_push_str(WebscBuf *b, const char *s, size_t n, size_t max_bytes) {
    if (ext_reserve(b, n, max_bytes) != 0) {
        return -1;
    }
    if (n > 0) {
        memcpy(b->data + b->len, s, n);
        b->len += n;
    }
    b->data[b->len] = '\0';
    return 0;
}

static int ascii_ieq(const char *a, size_t alen, const char *b) {
    size_t blen = strlen(b);
    if (alen != blen) {
        return 0;
    }
    for (size_t i = 0; i < alen; i++) {
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) {
            return 0;
        }
    }
    return 1;
}

static size_t decode_entity(const char *s, size_t len, char *out_ch) {
    if (len < 2 || s[0] != '&') {
        return 0;
    }
    size_t span = len - 1 > 10 ? 10 : len - 1;
    const char *semi = memchr(s + 1, ';', span);
    if (!semi) {
        return 0;
    }
    size_t elen = (size_t)(semi - s) + 1;
    if (elen == 5 && ascii_ieq(s, 5, "&amp;")) {
        *out_ch = '&';
    } else if (elen == 4 && ascii_ieq(s, 4, "&lt;")) {
        *out_ch = '<';
    } else if (elen == 4 && ascii_ieq(s, 4, "&gt;")) {
        *out_ch = '>';
    } else if (elen == 6 && ascii_ieq(s, 6, "&quot;")) {
        *out_ch = '"';
    } else if (elen == 5 && ascii_ieq(s, 5, "&#39;")) {
        *out_ch = '\'';
    } else {
        return 0;
    }
    return elen;
}

static int extract_href(const char *tag, size_t tag_len, const char **href_out, size_t *href_len) {
    for (size_t i = 0; i + 5 < tag_len; i++) {
        if (tolower((unsigned char)tag[i]) == 'h' &&
            tolower((unsigned char)tag[i + 1]) == 'r' &&
            tolower((unsigned char)tag[i + 2]) == 'e' &&
            tolower((unsigned char)tag[i + 3]) == 'f') {
            size_t j = i + 4;
            while (j < tag_len && isspace((unsigned char)tag[j])) {
                j++;
            }
            if (j >= tag_len || tag[j] != '=') {
                continue;
            }
            j++;
            while (j < tag_len && isspace((unsigned char)tag[j])) {
                j++;
            }
            if (j >= tag_len) {
                return 0;
            }
            char quote = 0;
            if (tag[j] == '"' || tag[j] == '\'') {
                quote = tag[j++];
            }
            size_t start = j;
            while (j < tag_len) {
                if (quote) {
                    if (tag[j] == quote) {
                        break;
                    }
                } else if (isspace((unsigned char)tag[j])) {
                    break;
                }
                j++;
            }
            *href_out = tag + start;
            *href_len = j - start;
            return 1;
        }
    }
    return 0;
}

static void push_space_once(WebscBuf *b, int *need_space, size_t max_bytes) {
    if (!*need_space || b->len == 0) {
        return;
    }
    if (b->data[b->len - 1] != ' ' && b->data[b->len - 1] != '\n') {
        (void)ext_push_byte(b, ' ', max_bytes);
    }
    *need_space = 0;
}

int websc_extract_html(const char *html, size_t html_len,
                       size_t max_out_bytes, WebscExtracted *out) {
    memset(out, 0, sizeof(*out));
    if (!html) {
        return -1;
    }

    int in_tag = 0;
    int skip_script = 0;
    int skip_style = 0;
    int in_title = 0;
    int text_space = 0;
    int title_space = 0;

    size_t i = 0;
    while (i < html_len) {
        if (!in_tag && html[i] == '<') {
            in_tag = 1;
            size_t tag_start = i + 1;
            size_t tag_end = tag_start;
            while (tag_end < html_len && html[tag_end] != '>') {
                tag_end++;
            }
            size_t tlen = tag_end - tag_start;
            const char *t = html + tag_start;

            int is_close = 0;
            size_t name_start = 0;
            if (tlen > 0 && t[0] == '/') {
                is_close = 1;
                name_start = 1;
            }
            size_t name_end = name_start;
            while (name_end < tlen && !isspace((unsigned char)t[name_end]) && t[name_end] != '/') {
                name_end++;
            }
            size_t nlen = name_end - name_start;
            const char *name = t + name_start;

            if (!is_close) {
                if (ascii_ieq(name, nlen, "script")) {
                    skip_script = 1;
                } else if (ascii_ieq(name, nlen, "style")) {
                    skip_style = 1;
                } else if (ascii_ieq(name, nlen, "title")) {
                    in_title = 1;
                } else if (ascii_ieq(name, nlen, "a")) {
                    const char *href = NULL;
                    size_t hlen = 0;
                    if (extract_href(t, tlen, &href, &hlen) && hlen > 0) {
                        if (ext_push_str(&out->links, href, hlen, max_out_bytes) != 0 ||
                            ext_push_byte(&out->links, '\n', max_out_bytes) != 0) {
                            websc_extracted_free(out);
                            return -1;
                        }
                        out->link_count++;
                    }
                } else if (ascii_ieq(name, nlen, "p") || ascii_ieq(name, nlen, "br") ||
                           ascii_ieq(name, nlen, "div") || ascii_ieq(name, nlen, "li") ||
                           ascii_ieq(name, nlen, "h1") || ascii_ieq(name, nlen, "h2") ||
                           ascii_ieq(name, nlen, "h3")) {
                    if (out->text.len > 0 && out->text.data[out->text.len - 1] != '\n') {
                        (void)ext_push_byte(&out->text, '\n', max_out_bytes);
                    }
                    text_space = 0;
                }
            } else {
                if (ascii_ieq(name, nlen, "script")) {
                    skip_script = 0;
                } else if (ascii_ieq(name, nlen, "style")) {
                    skip_style = 0;
                } else if (ascii_ieq(name, nlen, "title")) {
                    in_title = 0;
                }
            }

            i = (tag_end < html_len) ? (tag_end + 1) : html_len;
            in_tag = 0;
            continue;
        }

        if (skip_script || skip_style) {
            i++;
            continue;
        }

        char ch = html[i];
        size_t step = 1;
        if (ch == '&') {
            char decoded = 0;
            size_t eaten = decode_entity(html + i, html_len - i, &decoded);
            if (eaten > 0) {
                ch = decoded;
                step = eaten;
            }
        }

        if (isspace((unsigned char)ch)) {
            if (in_title) {
                title_space = 1;
            } else {
                text_space = 1;
            }
        } else {
            if (in_title) {
                push_space_once(&out->title, &title_space, max_out_bytes);
                if (ext_push_byte(&out->title, ch, max_out_bytes) != 0) {
                    websc_extracted_free(out);
                    return -1;
                }
            } else {
                push_space_once(&out->text, &text_space, max_out_bytes);
                if (ext_push_byte(&out->text, ch, max_out_bytes) != 0) {
                    websc_extracted_free(out);
                    return -1;
                }
            }
        }
        i += step;
    }

    return 0;
}

void websc_extracted_free(WebscExtracted *ex) {
    if (!ex) {
        return;
    }
    websc_buf_free(&ex->title);
    websc_buf_free(&ex->text);
    websc_buf_free(&ex->links);
    ex->link_count = 0;
}
