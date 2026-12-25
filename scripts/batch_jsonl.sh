#!/usr/bin/env bash
set -euo pipefail

usage() {
    cat <<'USAGE'
usage: scripts/batch_jsonl.sh -o <output.jsonl> [-i <targets.txt>] [-r <retries>] [-b <binary>]

Each non-empty, non-comment line in targets:
  <host> <port> <path> [max_bytes]
USAGE
}

out_file=""
targets_file=""
retries=2
bin_path=""

while getopts ":o:i:r:b:h" opt; do
    case "$opt" in
        o) out_file="$OPTARG" ;;
        i) targets_file="$OPTARG" ;;
        r) retries="$OPTARG" ;;
        b) bin_path="$OPTARG" ;;
        h) usage; exit 0 ;;
        *) usage; exit 2 ;;
    esac
done

if [ -z "$out_file" ]; then
    usage
    exit 2
fi

if ! [[ "$retries" =~ ^[0-9]+$ ]]; then
    echo "error: retries must be a non-negative integer" >&2
    exit 2
fi

repo_root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$repo_root"

if [ -z "$bin_path" ]; then
    if [ -x "$repo_root/build/websc_asan" ]; then
        bin_path="$repo_root/build/websc_asan"
    elif [ -x "$repo_root/build/websc" ]; then
        bin_path="$repo_root/build/websc"
    else
        echo "error: binary not found; run 'make check' first" >&2
        exit 1
    fi
fi

out_dir="$(dirname "$out_file")"
mkdir -p "$out_dir"

tmp_file="$(mktemp "${out_dir}/.websc_batch.XXXXXX")"
chmod 600 "$tmp_file"

cleanup() {
    rm -f "$tmp_file"
}
trap cleanup EXIT INT TERM

total=0
ok=0
failed=0

process_line() {
    local line="$1"
    # حذف کامنت و فاصله‌های ابتدا/انتها
    line="${line%%#*}"
    line="$(printf '%s' "$line" | sed -e 's/^[[:space:]]*//' -e 's/[[:space:]]*$//')"
    [ -z "$line" ] && return 0

    read -r host port path max_bytes <<< "$line"
    if [ -z "${host:-}" ] || [ -z "${port:-}" ] || [ -z "${path:-}" ]; then
        echo "skip invalid line: $line" >&2
        failed=$((failed + 1))
        return 0
    fi
    if [ -n "${max_bytes:-}" ] && ! [[ "$max_bytes" =~ ^[0-9]+$ ]]; then
        echo "skip invalid max_bytes: $line" >&2
        failed=$((failed + 1))
        return 0
    fi

    total=$((total + 1))
    local cmd=("$bin_path" --jsonl --retries "$retries" "$host" "$port" "$path")
    if [ -n "${max_bytes:-}" ]; then
        cmd+=("$max_bytes")
    fi

    if "${cmd[@]}" >> "$tmp_file"; then
        ok=$((ok + 1))
    else
        echo "failed target: $host:$port$path" >&2
        failed=$((failed + 1))
    fi
}

if [ -n "$targets_file" ]; then
    if [ ! -f "$targets_file" ]; then
        echo "error: targets file not found: $targets_file" >&2
        exit 1
    fi
    while IFS= read -r line || [ -n "$line" ]; do
        process_line "$line"
    done < "$targets_file"
else
    while IFS= read -r line || [ -n "$line" ]; do
        process_line "$line"
    done
fi

chmod 600 "$tmp_file"
mv -f "$tmp_file" "$out_file"
trap - EXIT INT TERM

echo "batch done: total=$total ok=$ok failed=$failed out=$out_file"
