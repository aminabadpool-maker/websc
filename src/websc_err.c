#include "websc_err.h"

const char *websc_err_reason(websc_err_code_t code) {
    switch (code) {
        case WEBSC_ERR_NONE:          return "ok";
        case WEBSC_ERR_SOCKET_CONNECT:return "socket_connect";
        case WEBSC_ERR_SOCKET_RESET:  return "socket_reset";
        case WEBSC_ERR_TIMEOUT:       return "timeout";
        case WEBSC_ERR_HDR_LIMIT:     return "hdr_limit";
        case WEBSC_ERR_CHUNK_HEX:     return "chunk_hex";
        case WEBSC_ERR_BODY_CAP:      return "body_cap";
        case WEBSC_ERR_REDIRECT_LOOP: return "redirect_loop";
        case WEBSC_ERR_PROTO:         return "proto";
        default:                      return "unknown";
    }
}
