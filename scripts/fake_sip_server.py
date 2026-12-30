#!/usr/bin/env python3
"""Minimal fake SIP registrar for local smoke tests: answers REGISTER with an NTLM challenge, then 403 or a simulated 200."""
import socket, sys
port = int(sys.argv[1]) if len(sys.argv) > 1 else 15060
srv = socket.socket(); srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(("127.0.0.1", port)); srv.listen(1)
print("listening", srv.getsockname()[1], flush=True)
conn, _ = srv.accept()


def receive():
    """b"" when the client is gone. Windows resets a connection that is closed
    with something unread; elsewhere it just ends."""
    try:
        return conn.recv(65536)
    except ConnectionResetError:
        return b""


n = 0
buf = b""
# The message fixture has no NTLM signing context. Accept the first REGISTER.
message = "--message" in sys.argv
while n < (1 if message else 2):
    data = receive()
    if not data: break
    buf += data
    if b"\r\n\r\n" not in buf: continue
    req, buf = buf.split(b"\r\n\r\n", 1)
    lines = req.decode(errors="replace").split("\r\n")
    print("REQ>", lines[0], flush=True)
    hdr = {l.split(":",1)[0].lower(): l.split(":",1)[1].strip() for l in lines[1:] if ":" in l}
    if n == 1 and hdr.get("authorization", "").startswith("NTLM "):
        print("NTLM response", flush=True)
    common = "".join(f"{k}: {hdr[k.lower()]}\r\n" for k in ("Via","From","To","Call-ID","CSeq") if k.lower() in hdr)
    if n == 0 and not message:
        resp = ("SIP/2.0 401 Unauthorized\r\n" + common +
                'WWW-Authenticate: NTLM realm="SIP Communications Service", targetname="fake.local", version=4\r\n'
                "Content-Length: 0\r\n\r\n")
    elif "--accept" in sys.argv:
        resp = "SIP/2.0 200 OK\r\n" + (common + "Expires: 3600\r\n" +
                ("Supported: msrtc-event-categories\r\n" if message else "") + "Content-Length: 0\r\n\r\n")
    else:
        resp = "SIP/2.0 403 Forbidden\r\n" + common + "Content-Length: 0\r\n\r\n"
    conn.sendall(resp.encode()); n += 1
if message:
    body = b"Local message"
    conn.sendall((
        "MESSAGE sip:test@example.org SIP/2.0\r\n"
        "Via: SIP/2.0/TCP 127.0.0.1;branch=z9hG4bK-local\r\n"
        "From: <sip:sender@example.org>;tag=sender\r\n"
        "To: <sip:test@example.org>;tag=test\r\n"
        "Call-ID: local-im@example.org\r\n"
        "CSeq: 1 MESSAGE\r\n"
        "User-Agent: BizLink 0.2 Sipe/1.25.0 (win-x86_64)\r\n"
        "Content-Type: text/plain; charset=UTF-8\r\n"
        f"Content-Length: {len(body)}\r\n\r\n"
    ).encode() + body)
    if "--readonly" in sys.argv:
        # A typing notice into a conversation this client never had (sent to
        # an earlier run): it must be answered, not left open.
        info = b'<?xml version="1.0"?><KeyboardActivity> <status status="idle" /></KeyboardActivity>'
        conn.sendall((
            "INFO sip:test@example.org SIP/2.0\r\n"
            "Via: SIP/2.0/TCP 127.0.0.1;branch=z9hG4bK-stale\r\n"
            "From: <sip:sender@example.org>;tag=old\r\n"
            "To: <sip:test@example.org>;tag=gone\r\n"
            "Call-ID: stale-dialog@example.org\r\n"
            "CSeq: 11 INFO\r\n"
            "User-Agent: RTCC/6.0.0.0\r\n"
            "Content-Type: application/xml\r\n"
            f"Content-Length: {len(info)}\r\n\r\n"
        ).encode() + info)
    conn.settimeout(4)
    if "--status" in sys.argv or "--idle" in sys.argv:
        import re

        def roaming(number, categories, answer=None):
            body = ('<roamingData xmlns="http://schemas.microsoft.com/2006/09/sip/roaming-self">'
                    '<categories xmlns="http://schemas.microsoft.com/2006/09/sip/categories" uri="sip:test@example.org">'
                    + categories + '</categories></roamingData>').encode()
            if answer:
                conn.sendall((answer + "Content-Type: application/vnd-microsoft-roaming-self+xml\r\n"
                              f"Content-Length: {len(body)}\r\n\r\n").encode() + body)
                return
            conn.sendall(("NOTIFY sip:test@example.org SIP/2.0\r\n"
                          f"Via: SIP/2.0/TCP 127.0.0.1;branch=z9hG4bK-roaming{number}\r\n"
                          "From: <sip:test@example.org>;tag=server\r\nTo: <sip:test@example.org>;tag=test\r\n"
                          f"Call-ID: roaming@example.org\r\nCSeq: {number} NOTIFY\r\n"
                          "Event: vnd-microsoft-roaming-self\r\nsubscription-state: active;expires=3600\r\n"
                          "Content-Type: application/vnd-microsoft-roaming-self+xml\r\n"
                          f"Content-Length: {len(body)}\r\n\r\n").encode() + body)

        roaming(1, "")
        if "--idle" in sys.argv:
            # Nobody at the computer: only its own state changes, and the answer of
            # the server, "Inactive" for all of the user, must not stay afterwards.
            wanted = [{("machineState", "3500"), ("userState", "3500")}, {("machineState", "5000")}, {("machineState", "3500")}]
            for step, states in enumerate(wanted, 1):
                while b"</publish>" not in buf:
                    chunk = receive()
                    if not chunk:
                        sys.exit(f"No publication {step}")
                    buf += chunk
                request, buf = buf.split(b"</publish>", 1)
                head, body = request[request.rfind(b"SERVICE sip:"):].decode().split("\r\n\r\n", 1)
                sent = re.findall(r'categoryName="state" instance="(\d+)" container="(\d+)" version="(\d+)" expireType="(\w+)">'
                                  r'.*?xsi:type="(\w+)"><availability>(\d+)', body)
                print("PUBLISH", sent, flush=True)
                if {item[4:] for item in sent} != states or any(int(item[2]) != step - 1 for item in sent):
                    sys.exit(f"Wrong publication {step}: {sent}")
                xsi = 'xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance"'
                own = "".join(f'<category name="state" instance="{i}" publishTime="2026-12-22T00:00:00Z" container="{c}" version="{int(v) + 1}" expireType="{e}">'
                              f'<state {xsi} xsi:type="{kind}"><availability>{a}</availability></state></category>'
                              for i, c, v, e, kind, a in sent)
                total = max(int(item[5]) for item in sent)
                keep = "".join(line + "\r\n" for line in head.split("\r\n")[1:]
                               if line.split(":")[0].lower() in ("via", "from", "to", "call-id", "cseq"))
                roaming(0, own + f'<category name="state" instance="1" publishTime="2026-12-22T00:00:00Z" container="2" version="{step}" expireType="user">'
                        f'<state {xsi} xsi:type="aggregateState"><availability>{total}</availability></state></category>',
                        "SIP/2.0 200 OK\r\n" + keep)
            print("Idle told", flush=True)
            while receive():
                pass
            sys.exit(0)
        # In a call the server's aggregate says "on the phone". A publication
        # refused with 409 (version conflict) and repeated at that moment must
        # not turn the user's own state into 18500, "Appear offline".
        published = []
        while len(published) < 2:
            chunk = receive()
            if not chunk:
                sys.exit(f"Only {len(published)} publications")
            buf += chunk
            while b"</publish>" in buf:
                request, buf = buf.split(b"</publish>", 1)
                request = request[request.rfind(b"SERVICE sip:"):].decode()
                head, body = request.split("\r\n\r\n", 1)
                states = re.findall(r'xsi:type="(userState|machineState)"><availability>(\d+)', body)
                published.append(states)
                print("PUBLISH", states, flush=True)
                if len(published) > 1:
                    break
                roaming(2, '<category name="state" instance="1" publishTime="2026-12-22T00:00:00Z" container="2" version="2" expireType="user">'
                           '<state xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" xsi:type="aggregateState"><availability>6500</availability>'
                           '<activity token="on-the-phone"/></state></category>')
                keep = "".join(line + "\r\n" for line in head.split("\r\n")[1:]
                               if line.split(":")[0].lower() in ("via", "from", "to", "call-id", "cseq"))
                fault = ('<Fault xmlns="http://schemas.microsoft.com/2006/09/sip/fault"><Faultcode>Client.BadCall.WrongDelta</Faultcode>'
                         '<details><operation index="1" version="0" curVersion="1"/></details></Fault>')
                conn.sendall(("SIP/2.0 409 Conflict\r\n" + keep + "Content-Type: application/msrtc-fault+xml\r\n"
                              f"Content-Length: {len(fault)}\r\n\r\n" + fault).encode())
        if not published[1] or any(value != "3500" for _, value in published[1]):
            sys.exit(f"Wrong status during a call: {published[1]}")
        print("Status kept", flush=True)
        while receive():
            pass
        sys.exit(0)
    if "--outbound" in sys.argv:
        import base64
        invites = 0
        while True:
            while b"\r\n\r\n" not in buf:
                chunk = receive()
                if not chunk:
                    break
                buf += chunk
            if b"\r\n\r\n" not in buf:
                break
            head, buf = buf.split(b"\r\n\r\n", 1)
            lines = head.decode().split("\r\n")
            fields = {k.lower(): v.strip() for k, v in
                      (line.split(":", 1) for line in lines[1:] if ":" in line)}
            size = int(fields.get("content-length", 0))
            while len(buf) < size:
                chunk = receive()
                if not chunk:
                    sys.exit("Truncated SIP body")
                buf += chunk
            buf = buf[size:]
            if lines[0].startswith("MESSAGE "):
                sys.exit("Unexpected additional MESSAGE")
            if not lines[0].startswith("INVITE "):
                continue
            invites += 1
            assert "sip:sender@example.org" in fields["to"]
            payload = fields["ms-text-format"].split("ms-body=")[1]
            assert base64.b64decode(payload).decode() == "Привет BizLink"
            fields["to"] += ";tag=local"
            headers = "".join(f"{k}: {fields[k.lower()]}\r\n"
                              for k in ("Via", "From", "To", "Call-ID", "CSeq"))
            conn.sendall(("SIP/2.0 200 OK\r\n" + headers +
                          "Contact: <sip:sender@example.org>\r\n"
                          "Supported: ms-text-format\r\nContent-Length: 0\r\n\r\n").encode())
        assert invites == 1
        print("Single INVITE accepted")
        conn.close()
        sys.exit(0)
    while True:
        chunk = receive()
        if not chunk:
            break
        buf += chunk
        # "Which client do you use": answered as the person's client would.
        # Skype on a phone is answered for by the server.
        for who, status, agent in ((b"quiet", "200 OK", "User-Agent: SkyWork-Business/0.1.0"),
                                   (b"linuxref", "200 OK", "Server: RTCC/7.0.0.0 UCWA/7.0.0.0 SfBLinuxRef/0.1"),
                                   (b"mobile", "405 Method Not Allowed", "Server: RTCC/7.0.0.0 UCWA/7.0.0.0 AndroidLync/6.40.0.32")):
            start = buf.find(b"OPTIONS sip:" + who + b"@example.org")
            end = buf.find(b"\r\n\r\n", start)
            if start >= 0 and end >= 0:
                lines = buf[start:end].decode().split("\r\n")[1:]
                buf = buf[:start] + buf[end + 4:]
                keep = [line for line in lines if line.split(":")[0].lower() in ("via", "from", "to", "call-id", "cseq")]
                conn.sendall((f"SIP/2.0 {status}\r\n" + "\r\n".join(keep) +
                              f"\r\n{agent}\r\nContent-Length: 0\r\n\r\n").encode())
        assert b" sip:unopened@example.org" not in buf, "an edit opened a conversation"
        # A reaction with no conversation open: an empty INVITE, then the notice.
        for kind in (b"INVITE", b"INFO"):
            start = buf.find(kind + b" sip:react@example.org")
            end = buf.find(b"\r\n\r\n", start)
            if start < 0 or end < 0:
                continue
            lines = buf[start:end].decode().split("\r\n")[1:]
            fields = {k.lower(): v.strip() for k, v in (line.split(":", 1) for line in lines)}
            stop = end + 4 + int(fields["content-length"])
            if len(buf) < stop:
                continue
            body, buf = buf[end + 4:stop], buf[:start] + buf[stop:]
            if kind == b"INVITE":
                assert "ms-text-format" not in fields and "ms-conversation-id" in fields
                fields["to"] += ";tag=react"
            keep = "".join(f"{k}: {fields[k.lower()]}\r\n" for k in ("Via", "From", "To", "Call-ID", "CSeq"))
            conn.sendall(("SIP/2.0 200 OK\r\n" + keep + "Contact: <sip:react@example.org>\r\n"
                          "Supported: ms-text-format\r\nContent-Length: 0\r\n\r\n").encode())
            if kind == b"INFO":
                if b"<bizlinkEdit " in body:
                    assert b'<bizlinkEdit message="test:0:1" text="YQpi" revision="2" answer="0" />' in body, body
                    if "changed" in globals():
                        continue
                    changed = True
                    print("EDIT", flush=True)
                    for n, (text, answer) in enumerate((("", 1), ("0JTQsAo8Yj4=", 0)), 11):
                        info = ('<?xml version="1.0"?><KeyboardActivity> <status status="idle" />'
                                f'<bizlinkEdit message="test:0:1" text="{text}" revision="2" answer="{answer}" /></KeyboardActivity>').encode()
                        conn.sendall(("INFO sip:test@example.org SIP/2.0\r\n"
                                      f"Via: SIP/2.0/TCP 127.0.0.1;branch=z9hG4bK-edit{n}\r\n"
                                      f"From: {fields['to']}\r\nTo: {fields['from']}\r\n"
                                      f"Call-ID: {fields['call-id']}\r\nCSeq: {n} INFO\r\n"
                                      "Content-Type: application/xml\r\n"
                                      f"Content-Length: {len(info)}\r\n\r\n").encode() + info)
                    continue
                assert '<bizlinkReaction message="test:0:0" emoji="❤️" confirm="0" />'.encode() in body, body
                assert b'<status status="idle" />' in body
                if "reacted" in globals():
                    continue
                reacted = True
                print("REACTION", flush=True)
                for n, (emoji, confirm) in enumerate((("❤️", 1), ("👍", 0)), 1):
                    info = ('<?xml version="1.0"?><KeyboardActivity> <status status="idle" />'
                            f'<bizlinkReaction message="test:0:0" emoji="{emoji}" confirm="{confirm}" /></KeyboardActivity>').encode()
                    conn.sendall(("INFO sip:test@example.org SIP/2.0\r\n"
                                  f"Via: SIP/2.0/TCP 127.0.0.1;branch=z9hG4bK-react{n}\r\n"
                                  f"From: {fields['to']}\r\nTo: {fields['from']}\r\n"
                                  f"Call-ID: {fields['call-id']}\r\nCSeq: {n} INFO\r\n"
                                  "Content-Type: application/xml\r\n"
                                  f"Content-Length: {len(info)}\r\n\r\n").encode() + info)
        # Status of people outside the contact list: one is here, one on another pool.
        mark = buf.find(b'id="63792025"')
        end = buf.find(b"</batchSub>", mark)
        if mark >= 0 and end >= 0:
            start = buf.rfind(b"SUBSCRIBE sip:", 0, mark)
            head, asked = buf[start:end].decode().split("\r\n\r\n", 1)
            buf = buf[:start] + buf[end + len(b"</batchSub>"):]
            lines = head.split("\r\n")
            assert "Expires: 0" in lines and not any(line.startswith("To:") and "tag=" in line for line in lines)
            here = "sip:near@example.org" in asked
            who, name, availability = (("near", "Near Person", 6500) if here else ("far", "Far Person", 3500))
            assert lines[0].split()[1] == ("sip:test@example.org" if here else "sip:pool2@example.org")
            print("POLL", who, flush=True)
            card = (f'<categories xmlns="http://schemas.microsoft.com/2006/09/sip/categories" uri="sip:{who}@example.org">'
                    '<category name="contactCard" instance="0" publishTime="2026-12-22T00:00:00Z"><contactCard><identity><name>'
                    f'<displayName>{name}</displayName></name></identity></contactCard></category>'
                    '<category name="state" instance="1" publishTime="2026-12-22T00:00:00Z"><state>'
                    f'<availability>{availability}</availability>'
                    + ('<device>computer</device><timeZoneName>RTZ 9</timeZoneName>' if here else '<device>web</device>') +
                    '</state></category></categories>')
            # Always sends the other one elsewhere: the client must not follow that twice.
            away = ('<list xmlns="urn:ietf:params:xml:ns:rlmi" uri="sip:test@example.org" version="0" fullState="false">'
                    '<resource uri="sip:far@example.org"><instance id="0" state="resubscribe" '
                    'poolFqdn="sip:pool2@example.org"/></resource>'
                    '<resource uri="sip:gone@example.org"><instance id="0" state="terminated" reason="Target is disabled" statusCode="480"/>'
                    '</resource></list>')
            if here:   # an account nobody is signed in to
                card += ("\r\n--b1\r\nContent-Type: application/msrtc-event-categories+xml\r\n\r\n"
                         '<categories xmlns="http://schemas.microsoft.com/2006/09/sip/categories" uri="sip:idle@example.org">'
                         '<category name="state"/></categories>')
            body = ("--b1\r\nContent-Type: application/rlmi+xml\r\n\r\n" + away +
                    "\r\n--b1\r\nContent-Type: application/msrtc-event-categories+xml\r\n\r\n" + card + "\r\n--b1--\r\n")
            keep = [line for line in lines if line.split(":")[0].lower() in ("via", "from", "to", "call-id", "cseq")]
            conn.sendall(("SIP/2.0 200 OK\r\n" + "\r\n".join(keep) +
                          "\r\nEvent: presence\r\nExpires: 0\r\nms-piggyback-cseq: 1\r\nsubscription-state: terminated;expires=0\r\n"
                          'Content-Type: multipart/related; type="application/rlmi+xml";boundary=b1\r\n'
                          f"Content-Length: {len(body)}\r\n\r\n" + body).encode())
    if "--readonly" in sys.argv:
        if b"private-draft" in buf or any(line.startswith((b"MESSAGE ", b"INVITE ", b"INFO "))
                                         for line in buf.splitlines()):
            sys.exit("Unexpected outgoing message or typing indication")
        print("No outgoing IM")
        if any(b"Call-ID: stale-dialog@example.org" in part and part.lstrip().startswith(b"SIP/2.0 481")
               for part in buf.split(b"\r\n\r\n")):
            print("Stale INFO answered")
    if any(b"Call-ID: local-im@example.org" in part and b"CSeq: 1 MESSAGE" in part
           and b"SIP/2.0 200 OK" in part for part in buf.split(b"\r\n\r\n")):
        print("MESSAGE acknowledged")
else:
    import time
    time.sleep(1)
conn.close()
