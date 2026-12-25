#!/usr/bin/env bash
set -euo pipefail

BIN="${1:-build/release/websc}"
[ -x "$BIN" ] || { echo "MISSING_BIN=$BIN"; exit 2; }

python3 - "$BIN" <<'PY'
import socket, subprocess, sys, threading, time, json

BIN = sys.argv[1]

def start_server(handler):
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", 0))
    srv.listen(16)
    srv.settimeout(3.0)
    port = srv.getsockname()[1]
    stop = threading.Event()

    def loop():
        while not stop.is_set():
            try:
                conn, _ = srv.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            threading.Thread(target=handle_conn, args=(conn, handler), daemon=True).start()

    def handle_conn(conn, h):
        try:
            conn.settimeout(2.0)
            req = b""
            while b"\r\n\r\n" not in req and len(req) < 8192:
                chunk = conn.recv(1024)
                if not chunk:
                    break
                req += chunk
            h(conn, req)
        except Exception:
            pass
        finally:
            try:
                conn.close()
            except Exception:
                pass

    t = threading.Thread(target=loop, daemon=True)
    t.start()
    return srv, port, stop

def run_cli(args):
    p = subprocess.run([BIN] + args, capture_output=True, text=True, timeout=5)
    return p.returncode, p.stdout, p.stderr

# 1) Redirect chain: /a -> /b -> /ok
def h_redir(conn, req):
    line = req.splitlines()[0] if req else b""
    if b" /a " in line:
        conn.sendall(b"HTTP/1.1 302 Found\r\nLocation: /b\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
    elif b" /b " in line:
        conn.sendall(b"HTTP/1.1 302 Found\r\nLocation: /ok\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
    else:
        body = b"<h1>OK</h1><p>final</p>"
        conn.sendall(f"HTTP/1.1 200 OK\r\nContent-Length: {len(body)}\r\nConnection: close\r\n\r\n".encode() + body)

srv, port, stop = start_server(h_redir)
try:
    rc, out, err = run_cli(["--jsonl", "--max-redirects", "3", "127.0.0.1", str(port), "/a", "4096"])
    assert rc == 0, f"redir ok failed: rc={rc} err={err}"
    rc2, out2, err2 = run_cli(["--jsonl", "--max-redirects", "1", "127.0.0.1", str(port), "/a", "4096"])
    assert rc2 != 0, f"expected redirect limit failure, got rc=0 out={out2}"
finally:
    stop.set(); srv.close()

# 2) Fragmented chunked response + cap check
def h_chunked(conn, req):
    conn.sendall(b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n")
    for part in [b"5\r\n", b"hel", b"lo\r\n", b"6\r\n world", b"\r\n0\r\n\r\n"]:
        time.sleep(0.01)
        conn.sendall(part)

srv, port, stop = start_server(h_chunked)
try:
    rc, out, err = run_cli(["--jsonl", "127.0.0.1", str(port), "/", "8"])
    assert rc in (0, 1, 2, 3), f"unexpected crash rc={rc}"
    assert rc < 128, f"signal crash rc={rc} err={err}"
    for line in out.strip().splitlines():
        if line.startswith("{"):
            obj = json.loads(line)
            if "body_len" in obj:
                assert obj["body_len"] <= 8, f"cap violated: {obj}"
finally:
    stop.set(); srv.close()

# 3) Closed port + retries
s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
s.bind(("127.0.0.1", 0))
closed_port = s.getsockname()[1]
s.close()

t0 = time.monotonic()
rc, out, err = run_cli(["--retries", "1", "127.0.0.1", str(closed_port), "/", "1024"])
dt = time.monotonic() - t0
assert rc != 0 and rc < 128, f"closed port bad rc={rc} err={err}"
assert dt < 4.5, f"hung too long: {dt:.2f}s"

import struct

# 4) Redirect loops: direct (/loop -> /loop) and cycle (/c1 -> /c2 -> /c1)
def h_loop_direct(conn, req):
    conn.sendall(b"HTTP/1.1 302 Found\r\nLocation: /loop\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")

srv, port, stop = start_server(h_loop_direct)
try:
    rc, out, err = run_cli(["--jsonl", "--max-redirects", "3", "127.0.0.1", str(port), "/loop", "1024"])
    assert rc != 0 and rc < 128, f"direct loop bad rc={rc} err={err}"
finally:
    stop.set(); srv.close()

def h_loop_cycle(conn, req):
    line = req.splitlines()[0] if req else b""
    nxt = b"/c2" if b" /c1 " in line else b"/c1"
    conn.sendall(b"HTTP/1.1 302 Found\r\nLocation: " + nxt + b"\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")

srv, port, stop = start_server(h_loop_cycle)
try:
    rc, out, err = run_cli(["--jsonl", "--max-redirects", "4", "127.0.0.1", str(port), "/c1", "1024"])
    assert rc != 0 and rc < 128, f"cycle loop bad rc={rc} err={err}"
finally:
    stop.set(); srv.close()

# 5) Abrupt RST after partial headers
def h_rst(conn, req):
    conn.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: 500\r\n")
    conn.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
    conn.close()

srv, port, stop = start_server(h_rst)
try:
    rc, out, err = run_cli(["--retries", "1", "127.0.0.1", str(port), "/", "1024"])
    assert rc != 0 and rc < 128, f"rst bad rc={rc} err={err}"
finally:
    stop.set(); srv.close()

print("CLI_NET_MOCK_OK")
PY
