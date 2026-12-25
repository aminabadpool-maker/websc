#!/usr/bin/env bash
set -u

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TMP_DIR="$HOME/tmp_websc"
LOG_FILE="$TMP_DIR/suite.log"
CC_BIN="${CC:-clang}"
CORE_SRCS="src/websc_http.c src/websc_html.c src/websc_retry.c src/websc_redirect.c"

mkdir -p "$TMP_DIR"
: > "$LOG_FILE"

echo "=== [1/4] build main ===" | tee -a "$LOG_FILE"
"$CC_BIN" -std=c11 -O1 -I"$ROOT_DIR/include" -Wall -Wextra -Werror \
  "$ROOT_DIR/src/main.c" $CORE_SRCS -lm -o "$TMP_DIR/websc_bin" >>"$LOG_FILE" 2>&1
echo "RC_MAIN=$?" | tee -a "$LOG_FILE"

echo "=== [2/4] build & run unit ===" | tee -a "$LOG_FILE"
"$CC_BIN" -std=c11 -O1 -I"$ROOT_DIR/include" -Wall -Wextra -Werror \
  "$ROOT_DIR/tests/test_websc.c" $CORE_SRCS -lm -o "$TMP_DIR/test_websc" >>"$LOG_FILE" 2>&1
echo "RC_UNIT_BUILD=$?" | tee -a "$LOG_FILE"
"$TMP_DIR/test_websc" >>"$LOG_FILE" 2>&1
echo "RC_UNIT_RUN=$?" | tee -a "$LOG_FILE"

echo "=== [3/4] build & run stress ===" | tee -a "$LOG_FILE"
"$CC_BIN" -std=c11 -O2 -I"$ROOT_DIR/include" -Wall -Wextra -Werror \
  "$ROOT_DIR/tests/stress_websc.c" $CORE_SRCS -lm -o "$TMP_DIR/stress_websc" >>"$LOG_FILE" 2>&1
echo "RC_STRESS_BUILD=$?" | tee -a "$LOG_FILE"
"$TMP_DIR/stress_websc" >>"$LOG_FILE" 2>&1
echo "RC_STRESS_RUN=$?" | tee -a "$LOG_FILE"

echo "=== [4/4] optional ubsan ===" | tee -a "$LOG_FILE"
if [ "${UBSAN:-0}" = "1" ]; then
  "$CC_BIN" -std=c11 -O1 -I"$ROOT_DIR/include" -Wall -Wextra -Werror -fsanitize=undefined \
    "$ROOT_DIR/tests/test_websc.c" $CORE_SRCS -lm -o "$TMP_DIR/test_ubsan" >>"$LOG_FILE" 2>&1
  echo "RC_UBSAN_BUILD=$?" | tee -a "$LOG_FILE"
  "$TMP_DIR/test_ubsan" >>"$LOG_FILE" 2>&1
  echo "RC_UBSAN_RUN=$?" | tee -a "$LOG_FILE"
else
  echo "SKIP_UBSAN (set UBSAN=1 to run)" | tee -a "$LOG_FILE"
fi

echo "LOG_SAVED=$LOG_FILE"

echo "=== [5/5] negative stress ===" | tee -a "$LOG_FILE"
"$CC_BIN" -std=c11 -O2 -Wall -Wextra -Werror -DSTANDALONE_NEG_STRESS \
  "$ROOT_DIR/tests/stress_negatives.c" -o "$TMP_DIR/neg_stress" >>"$LOG_FILE" 2>&1
echo "RC_NEG_BUILD=$?" | tee -a "$LOG_FILE"
"$TMP_DIR/neg_stress" >>"$LOG_FILE" 2>&1
echo "RC_NEG_RUN=$?" | tee -a "$LOG_FILE"
