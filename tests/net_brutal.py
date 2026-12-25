import os, socket, struct, subprocess, threading

BIN = os.environ["BIN"]

def run_case(name, fn, args, tmo):
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", 0))
    srv.listen(4)
    port = srv.getsockname()[1]

    def worker():
        conn, _ = srv.accept()
        try:
            conn.settimeout(2.0)
            conn.recv(4096)
            fn(conn)
        finally:
            conn.close()
            srv.close()

    th = threading.Thread(target=worker, daemon=True)
    th.start()
    proc = subprocess.run(
        [BIN] + args + ["127.0.0.1", str(port), "/", "1024"],
        capture_output=True,
        timeout=tmo,
    )
    th.join(timeout=1.0)
    print(name, "rc=", proc.returncode, "err=", proc.stderr)

def bad_chunk_hex(conn):
    conn.sendall(b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nZZZZ\r\nabc\r\n0\r\n\r\n")

def rst_mid_chunk(conn):
    conn.sendall(b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhel")
    conn.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))

run_case("bad_chunk_hex", bad_chunk_hex, ["--jsonl"], 5)
run_case("rst_mid_chunk", rst_mid_chunk, ["--retries", "1"], 5)
