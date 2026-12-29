#ifndef WEBSC_ERR_H
#define WEBSC_ERR_H

typedef enum {
    WEBSC_ERR_NONE = 0,
    WEBSC_ERR_SOCKET_CONNECT,
    WEBSC_ERR_SOCKET_RESET,
    WEBSC_ERR_TIMEOUT,
    WEBSC_ERR_HDR_LIMIT,
    WEBSC_ERR_CHUNK_HEX,
    WEBSC_ERR_BODY_CAP,
    WEBSC_ERR_REDIRECT_LOOP,
    WEBSC_ERR_PROTO
} websc_err_code_t;

const char *websc_err_reason(websc_err_code_t code);

#endif
