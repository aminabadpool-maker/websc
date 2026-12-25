#!/usr/bin/env bash
set -euo pipefail

usage() {
    cat <<'USAGE'
usage: scripts/summarize_jsonl.sh [-i <file.jsonl>]
USAGE
}

repo_root="$(cd "$(dirname "$0")/.." && pwd)"
input_file="$repo_root/out/targets.jsonl"

while getopts ":i:h" opt; do
    case "$opt" in
        i) input_file="$OPTARG" ;;
        h) usage; exit 0 ;;
        *) usage; exit 2 ;;
    esac
done

if [ ! -f "$input_file" ]; then
    echo "error: file not found: $input_file" >&2
    exit 1
fi

awk '
function extract_uint(line, key,    pat, s, m) {
    pat = "\"" key "\":[ ]*[0-9]+"
    if (match(line, pat)) {
        s = substr(line, RSTART, RLENGTH)
        sub("^[^0-9]*", "", s)
        return s + 0
    }
    return -1
}

{
    line = $0
    gsub(/^[[:space:]]+|[[:space:]]+$/, "", line)
    if (line == "") next

    status = extract_uint(line, "status")
    links = extract_uint(line, "links")
    body_bytes = extract_uint(line, "body_bytes")

    if (status < 0 || links < 0) {
        invalid++
        next
    }

    total++
    statuses[status]++
    total_links += links
    if (body_bytes >= 0) {
        total_bytes += body_bytes
    }
}

END {
    printf "total=%d invalid=%d links_total=%d body_bytes_total=%d\n",
           total + 0, invalid + 0, total_links + 0, total_bytes + 0
    n = asorti(statuses, keys)
    if (n > 0) {
        printf "statuses:"
        for (i = 1; i <= n; i++) {
            k = keys[i]
            printf " %s=%d", k, statuses[k]
        }
        printf "\n"
    }
}
' "$input_file"
