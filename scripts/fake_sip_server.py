#!/usr/bin/env python3
"""Minimal fake SIP registrar for local smoke tests: answers REGISTER with an NTLM challenge, then 403."""
import socket, sys
port = int(sys.argv[1]) if len(sys.argv) > 1 else 15060
srv = socket.socket(); srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(("127.0.0.1", port)); srv.listen(1)
print("listening", port, flush=True)
conn, _ = srv.accept()
n = 0
buf = b""
while n < 2:
    data = conn.recv(65536)
    if not data: break
    buf += data
    if b"\r\n\r\n" not in buf: continue
    req, buf = buf.split(b"\r\n\r\n", 1)
    lines = req.decode(errors="replace").split("\r\n")
    print("REQ>", lines[0], flush=True)
    hdr = {l.split(":",1)[0].lower(): l.split(":",1)[1].strip() for l in lines[1:] if ":" in l}
    common = "".join(f"{k}: {hdr[k.lower()]}\r\n" for k in ("Via","From","To","Call-ID","CSeq") if k.lower() in hdr)
    if n == 0:
        resp = ("SIP/2.0 401 Unauthorized\r\n" + common +
                'WWW-Authenticate: NTLM realm="SIP Communications Service", targetname="fake.local", version=4\r\n'
                "Content-Length: 0\r\n\r\n")
    else:
        resp = "SIP/2.0 403 Forbidden\r\n" + common + "Content-Length: 0\r\n\r\n"
    conn.sendall(resp.encode()); n += 1
import time; time.sleep(1); conn.close()
