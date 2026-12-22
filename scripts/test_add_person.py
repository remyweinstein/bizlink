"""Adding a person to a direct call: AddPersonTest against a loopback-only fake server."""
import re
import socket
import subprocess
import sys

client, scenario = sys.argv[1:]
FOCUS = "sip:test@example.org;gruu;opaque=app:conf:focus:id:NEW1"
SDP = "\r\n".join(["v=0", "o=- 0 0 IN IP4 192.0.2.1", "s=session", "c=IN IP4 192.0.2.1", "t=0 0",
                   "m=audio 50000 RTP/AVP 0", "a=ice-ufrag:abcd", "a=ice-pwd:abcdefghijklmnopqrstuvwx",
                   "a=candidate:1 1 UDP 2130706431 192.0.2.1 50000 typ host",
                   "a=candidate:1 2 UDP 2130705918 192.0.2.1 50001 typ host",
                   "a=rtcp:50001", "a=rtpmap:0 PCMU/8000", "a=encryption:optional", ""])
listener = socket.create_server(("127.0.0.1", 0))
listener.settimeout(10)
run = subprocess.Popen([client, str(listener.getsockname()[1]), scenario],
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
seen = []


def serve(conn):
    buf = b""
    while True:
        try:
            data = conn.recv(65536)
        except (ConnectionResetError, socket.timeout):
            return
        if not data:
            return
        buf += data
        while b"\r\n\r\n" in buf:
            head, rest = buf.split(b"\r\n\r\n", 1)
            lines = head.decode().split("\r\n")
            fields = {k.lower(): v.strip() for k, v in (line.split(":", 1) for line in lines[1:] if ":" in line)}
            size = int(fields.get("content-length", 0))
            if len(rest) < size:
                break
            body, buf = rest[:size].decode(), rest[size:]
            answer(conn, lines[0], fields, body)


def answer(conn, first, fields, body):
    if first.startswith("SIP/2.0"):
        return
    method, uri = first.split()[:2]
    code, extra, reply = "200 OK", "", ""
    if method == "REGISTER":
        extra = "Expires: 3600\r\n"
    elif method == "SERVICE" and "<addConference" in body:
        seen.append("create")
        extra = "Content-Type: application/cccp+xml\r\n"
        reply = ('<response xmlns="urn:ietf:params:xml:ns:cccp" code="success"><addConference>'
                 f'<conference-info xmlns="urn:ietf:params:xml:ns:conference-info" entity="{FOCUS}"/></addConference></response>')
    elif method == "INVITE" and "app:conf:focus:" in uri:
        seen.append("focus")
        extra = "Content-Type: application/cccp+xml\r\n"
        reply = '<response xmlns="urn:ietf:params:xml:ns:cccp" code="success"/>'
    elif method == "INVITE" and "app:conf:audio-video" in uri:
        seen.append("audio")
        if scenario == "refuse":
            code, extra = "500 The MCU rejected addConference request", 'ms-diagnostics: 3110;reason="The MCU rejected addConference request"\r\n'
        else:
            extra, reply = "Content-Type: application/sdp\r\n", SDP
    elif method == "INVITE" and "<Conferencing" in body:
        assert FOCUS in body and '<audio available="true"/>' in body, body
        who = re.search(r"sip:(\w+)@", uri)[1]
        seen.append("invite " + who)
        if who == "boris":
            code = "603 Decline"
    elif method == "INVITE":
        seen.append("direct")
        extra, reply = "Content-Type: application/sdp\r\n", SDP
    elif method == "BYE":
        seen.append("bye " + ("focus" if "focus" in uri else "conference" if "audio-video" in uri else "direct"))
    elif method == "SUBSCRIBE" and "app:conf:focus:" in uri and fields.get("expires") != "0":
        seen.append("subscribe")
    elif method not in ("SUBSCRIBE", "INFO"):
        return
    if "tag=" not in fields["to"]:
        fields["to"] += ";tag=server"
    keep = "".join(f"{k}: {fields[k.lower()]}\r\n" for k in ("Via", "From", "To", "Call-ID", "CSeq"))
    conn.sendall((f"SIP/2.0 {code}\r\n{keep}Contact: <{uri}>\r\n{extra}Content-Length: {len(reply)}\r\n\r\n{reply}").encode())
    if seen and seen[-1] == "subscribe" and method == "SUBSCRIBE":
        # The conversation opens: the client is told who is in it.
        info = (f'<conference-info xmlns="urn:ietf:params:xml:ns:conference-info" entity="{FOCUS}" state="full" version="1"/>')
        conn.sendall(("NOTIFY sip:test@example.org SIP/2.0\r\nVia: SIP/2.0/TCP 127.0.0.1;branch=z9hG4bK-conf\r\n"
                      f"From: {fields['to']}\r\nTo: {fields['from']}\r\nCall-ID: {fields['call-id']}\r\nCSeq: 1 NOTIFY\r\n"
                      "Event: conference\r\nsubscription-state: active;expires=3600\r\n"
                      "Content-Type: application/conference-info+xml\r\n"
                      f"Content-Length: {len(info)}\r\n\r\n{info}").encode())


try:
    connection, _ = listener.accept()
    connection.settimeout(10)
    serve(connection)
    output, errors = run.communicate(timeout=5)
finally:
    if run.poll() is None:
        run.kill()

lines = output.splitlines()
declined = "ERROR Invitation: boris@example.org declined the invitation or is unavailable"
refused = ("ERROR Could not add a participant: The server does not allow computer audio in conferences "
           "you organize. The call continues.")
errors_shown = [line for line in lines if line.startswith("ERROR")]
ok = run.returncode == 0 and lines[-1:] == ["DONE"] and seen.count("create") <= 1
if scenario == "accept":
    # The direct call ends only after the conference audio is there, and before anybody is invited.
    calls = [s for s in seen if s in ("direct", "audio", "bye direct", "invite anna", "invite boris")]
    ok = ok and calls == ["direct", "audio", "bye direct", "invite anna", "invite boris"]
    ok = ok and "REPLACED" in lines and errors_shown == [declined] and "ADDING 0 sip:anna@example.org" not in lines
elif scenario == "refuse":
    ok = ok and "KEPT" in lines and errors_shown == [refused] and "audio" in seen
    ok = ok and "bye direct" not in seen and not any(s.startswith("invite") for s in seen)
    ok = ok and "CALL sip:anna@example.org 5" not in lines
    ok = ok and lines.count("CHAT open") == lines.count("CHAT closed")
else:
    # The call was ended while the conference was being made: no trace of it is left.
    ok = ok and "bye direct" in seen and not errors_shown and not any(s.startswith("invite") for s in seen)
    ok = ok and "CALL conference 3" not in lines
if not ok:
    sys.exit(f"Unexpected exchange ({run.returncode})\n{seen}\n{output}\n{errors[-6000:]}")
