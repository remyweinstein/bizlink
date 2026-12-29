#!/usr/bin/env python3
# GPLv2+
"""A window shared over RDP in a call: RdpCallTest signs in twice, SIP goes between the two here."""
import os
import re
import socket
import subprocess
import sys
import tempfile
import threading

scenario = sys.argv[2]
logs = tempfile.TemporaryDirectory()   # not the user's own log
listener = socket.create_server(("127.0.0.1", 0))
listener.settimeout(10)
stderr = tempfile.TemporaryFile("w+", errors="replace")   # read at the end: nobody empties a pipe meanwhile
run = subprocess.Popen([sys.argv[1], str(listener.getsockname()[1]), scenario], stdout=subprocess.PIPE,
                       stderr=stderr, text=True, env={**os.environ, "RDP_CALL_DEBUG": "1", "BIZLINK_PAUSE_WAIT": "3", "BIZLINK_LOG_DIR": logs.name})
connections, lock, offers = {}, threading.Lock(), []


# the device that answers, as a server of SfB names it
DEVICE = "sip:boris@example.org;opaque=user:epid:AbCdEfGhIjKlMnOpQrStUvAA;gruu"


def offered_twice(message, sdp):
    """As SfB does it: the RDP line alone, then the same with a video line."""
    video = ("m=video 9 RTP/AVP 122\r\na=label:applicationsharing-video\r\na=rtpmap:122 X-H264UC/90000\r\n"
             "a=ice-ufrag:abcd\r\na=ice-pwd:abcdefghijklmnopqrstuvwx\r\n"
             "a=candidate:1 1 UDP 2130706431 127.0.0.1 9 typ host\r\n"
             "a=candidate:1 2 UDP 2130705918 127.0.0.1 10 typ host\r\na=sendonly\r\n")
    part = "--cut\r\nContent-Type: application/sdp\r\nContent-Transfer-Encoding: 7bit\r\n\r\n"
    body = f"{part}{sdp}\r\n{part}{sdp}{video}\r\n--cut--\r\n"
    head = message.split("\r\n\r\n", 1)[0]
    head = re.sub(r"(?im)^Content-Type:.*?\r?$", 'Content-Type: multipart/alternative;boundary="cut"\r', head)
    head = re.sub(r"(?im)^Content-Length:.*?\r?$", f"Content-Length: {len(body)}\r", head)
    return f"{head}\r\n\r\n{body}".encode()


def resized(head, body):
    return f"{re.sub(r'(?im)^Content-Length:.*?(?=\r?$)', f'Content-Length: {len(body)}', head)}\r\n\r\n{body}".encode()


def without_video(message):
    head, body = message.split("\r\n\r\n", 1)
    if head.lower().count("multipart/"):
        sys.exit("the offer of a screen is not a single one any more")
    return resized(head, body.split("m=video", 1)[0])


def video_declined(message):
    head, body = message.split("\r\n\r\n", 1)
    return resized(head, body + "m=video 0 RTP/AVP 122\r\n")


FOCUS = "sip:owner@example.org;gruu;opaque=app:conf:focus:id:M1"
PHONE = "sip:+15550100@example.org;user=phone"
roster, called = {}, []


def tell(who=None, state="", kind="partial"):
    """The meeting's server says who shows a screen (nobody without a state)."""
    screen = (f'<media id="4"><type>applicationsharing</type><status>sendonly</status>'
              f'<p7:media-state>{state}</p7:media-state></media>') if state else ""
    user = (f'<user entity="sip:{who}@example.org" state="full"><endpoint entity="{{1}}" p7:session-type="applicationsharing">'
            f'<status>connected</status>{screen}</endpoint></user>') if who else ""
    # somebody who came by phone, without the chat, and leaves when Dave shows his screen
    if kind == "full":
        user += (f'<user entity="{PHONE}" state="full"><display-text>Erin</display-text>'
                 '<endpoint entity="{2}" p7:session-type="audio-video"><status>connected</status>'
                 '<media id="1"><type>audio</type><status>sendrecv</status><p7:media-ingress-filter> block </p7:media-ingress-filter><p7:media-source-id>5</p7:media-source-id></media>'
                 '<media id="2"><type>video</type><status>sendonly</status><p7:media-source-id>6</p7:media-source-id></media></endpoint></user>')
    elif who == "dave":
        user += f'<user entity="{PHONE}" state="deleted"/>'
    info = ('<conference-info xmlns="urn:ietf:params:xml:ns:conference-info" '
            'xmlns:p7="http://schemas.microsoft.com/rtc/2005/08/confinfoextensions" '
            f'entity="{FOCUS}" state="{kind}"><users>{user}</users></conference-info>')
    roster["cseq"] = roster.get("cseq", 0) + 1
    with lock:
        roster["conn"].sendall((
            "NOTIFY sip:boris@example.org SIP/2.0\r\nVia: SIP/2.0/TCP 127.0.0.1;branch=z9hG4bK-conf\r\n"
            f"From: {roster['to']}\r\nTo: {roster['from']}\r\nCall-ID: {roster['call-id']}\r\nCSeq: {roster['cseq']} NOTIFY\r\n"
            "Event: conference\r\nsubscription-state: active;expires=3600\r\n"
            "Content-Type: application/conference-info+xml\r\n"
            f"Content-Length: {len(info)}\r\n\r\n{info}").encode())


def meeting_goes_on(line):
    if line == "PICTURE":
        roster["seen"] = True
        tell("carol", "connected")   # said again: nothing new
        tell("carol")
    elif "seen" not in roster:
        pass                         # the paused call is replaced by another
    elif line == "BORIS 5 screen" and "dave" not in roster:
        roster["dave"] = True
        tell("dave", "connected")
    elif line == "BORIS 5 screen":
        tell("dave", "connected")    # he has declined it: not asked again


def serve(conn):
    buf, me = b"", None
    while True:
        try:
            data = conn.recv(65536)
        except OSError:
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
            message, buf = head + b"\r\n\r\n" + rest[:size], rest[size:]
            method = fields.get("cseq", " ").split()[-1]
            if method == "REGISTER":
                me = re.search(r"sip:(\w+)@", fields["from"])[1]
                with lock:
                    connections[me] = conn
            if ":focus:" in lines[0] and method in ("INVITE", "SUBSCRIBE", "INFO", "BYE"):
                if "tag=" not in fields["to"]:
                    fields["to"] += ";tag=server"
                reply = '<response xmlns="urn:ietf:params:xml:ns:cccp" code="success"/>' if method == "INVITE" else ""
                keep = "".join(f"{k}: {fields[k.lower()]}\r\n" for k in ("Via", "From", "To", "Call-ID", "CSeq"))
                with lock:
                    conn.sendall((f"SIP/2.0 200 OK\r\n{keep}Contact: <{FOCUS}>\r\nContent-Type: application/cccp+xml\r\n"
                                  f"Content-Length: {len(reply)}\r\n\r\n{reply}").encode())
                if method == "SUBSCRIBE" and "conn" not in roster:
                    roster.update({k: fields[k] for k in ("from", "to", "call-id")}, conn=conn)
                    tell(kind="full")
                    tell("boris", "connected")   # himself: not a screen to look at
                    tell("carol", "joining")
                    tell("carol", "connected")
            elif ":focus:" in lines[0]:
                pass
            elif method in ("INVITE", "ACK", "BYE", "CANCEL"):
                if scenario in ("meeting", "present") and lines[0].startswith("INVITE"):
                    called.append(lines[0].split()[1])
                if scenario == "share" and lines[0].startswith("INVITE") and me == "anna" and "tag=" not in fields["to"]:
                    # Boris sees the RDP line alone; his answer says that he declines the video
                    message = without_video(message.decode())
                if lines[0].startswith("INVITE"):
                    offers.append(rest[:size].decode())
                    if scenario == "silent" and me == "anna" and "m=video" not in offers[-1]:
                        if "tag=" not in fields["to"]:
                            message = offered_twice(message.decode(), offers[-1])
                if scenario in ("share", "rdp", "present") and me == "boris" and lines[0].startswith("SIP/2.0 200") and "INVITE" in fields["cseq"]:
                    message = re.sub(r"(?im)^Contact:.*?(?=\r?$)", f"Contact: <{DEVICE}>", message.decode()).encode()
                    if scenario == "share":
                        message = video_declined(message.decode())
                other = connections["boris" if me == "anna" else "anna"]
                with lock:
                    other.sendall(message)
            elif method in ("REGISTER", "SUBSCRIBE", "SERVICE") and not lines[0].startswith("SIP/2.0"):
                if "tag=" not in fields["to"]:
                    fields["to"] += ";tag=server"
                keep = "".join(f"{k}: {fields[k.lower()]}\r\n" for k in ("Via", "From", "To", "Call-ID", "CSeq"))
                with lock:
                    conn.sendall(f"SIP/2.0 200 OK\r\n{keep}Expires: 3600\r\nContent-Length: 0\r\n\r\n".encode())


def accept():
    for _ in range(2):
        conn, _ = listener.accept()
        threading.Thread(target=serve, args=(conn,), daemon=True).start()


threading.Thread(target=accept, daemon=True).start()
watchdog = threading.Timer(35, run.kill)
watchdog.start()
lines = []
for line in run.stdout:
    lines.append(line.rstrip("\n"))
    if scenario == "meeting":
        meeting_goes_on(lines[-1])
run.wait()
watchdog.cancel()
stderr.seek(0)
output, errors = "\n".join(lines), stderr.read()
boris = [line for line in lines if not line.startswith("BORIS CONTROL") and line.startswith(("BORIS", "PICTURE", "VIDEO", "DONE", "ERROR"))]
# rung, accepted, connected, what is seen, the end
first = ["BORIS 1 screen", "BORIS 3 screen", "BORIS 4 screen", "PICTURE", "BORIS 5 screen"]
views = {"silent": [], "meeting": [], "late": ["PICTURE"], "early": ["PICTURE", "VIDEO"], "window": ["PICTURE"], "share": ["PICTURE"], "rdp": ["PICTURE"], "present": ["PICTURE"], "pause": ["VIDEO", "VIDEO"],
         "switch": ["VIDEO", "PICTURE", "VIDEO", "PICTURE", "VIDEO"]}[scenario]
ok = run.returncode == 0 and boris == ["BORIS 1 screen", "BORIS 3 screen", "BORIS 4 screen", *views,
                                       "BORIS 5 screen", "DONE"] \
    or run.returncode == 0 and scenario == "silent" and boris == [*first, *first, "DONE"] \
    or run.returncode == 0 and scenario == "meeting" and boris == [*first[:3], *first[:2], "BORIS 5 screen", *first[2:],
                                                                     "BORIS 1 screen", "BORIS 5 screen", "DONE"]
ok = ok and offers and all("m=applicationsharing" in o for o in offers)
if scenario == "window":
    # the size may come a little later
    ok = ok and [line for line in lines if line.startswith(("CONTROL ", "HEARD")) and line != "CONTROL 1 0x0"] == [
        "CONTROL 1 1000x600", "CONTROL 2 1000x600", "CONTROL 3 1000x600", "HEARD ask3 m9000@30,40 m1000@30,40 "]
    ok = ok and not any("m=video" in o for o in offers)
elif scenario in ("share", "rdp", "present"):
    if scenario == "present":   # not to the server of the sound: it would end the call there
        ok = ok and called and called[0] == "sip:owner@example.org;gruu;opaque=app:conf:applicationsharing:id:m1"
        ok = ok and "x-applicationsharing-role:sharer" in offers[0] and "a=setup:active" in offers[0]
    ok = ok and any("m=video" in o for o in offers) == (scenario == "share")
    ok = ok and [line for line in lines if line.startswith("ANNA CONTROL")] == [f"ANNA CONTROL {n}" for n in (1, 2, 1, 2, 3, 1)]
    ok = ok and [line for line in lines if line.startswith("BORIS CONTROL")] == [f"BORIS CONTROL {n}" for n in (1, 1, 2, 4, 2, 3, 1)]   # the size comes a little later
    # pressed while he had the control, let go when it was taken from him
    ok = ok and [line for line in lines if line.startswith("INPUT")] == ["INPUT 1 30,40 1", "INPUT 7 0,0 0"]
    ok = ok and "our screen goes over RDP" in errors and "ANNA 6 screen" not in lines
    # the viewer is told about the control under the address of its device
    ok = ok and DEVICE.encode("utf-16-le").hex(" ") in errors
elif scenario == "silent":
    # which of the offers was taken
    taken = re.findall(r"appshare: incoming screen sharing from \S+ over (\w+)", errors)
    ok = ok and "multipart/alternative" in errors and taken == ["video", "RDP"]
    ok = ok and "no answer over RDP, connecting once more" in errors
elif scenario == "meeting":
    # called again after the sign of a pause, to the server of the screens, and only for the one he wanted to see
    ok = ok and called and ":applicationsharing:id:M1" in called[0]
    ok = ok and all("x-applicationsharing-role:viewer" in o and "m=video" not in o for o in offers)
    ok = ok and errors.count("example.org shows a screen in the meeting") == 2 and errors.count("nobody shows a screen") == 1
    ok = ok and errors.count("calling the server of the meeting again") == 1
    # everybody is told of, with the chat or without it
    who = [line for line in lines if line.startswith("WHO ")]
    ok = ok and who[0] == "WHO begins" and f"WHO {PHONE} Erin 15 5 6" in who and f"WHO {PHONE} - 0 0 0" in who
    ok = ok and "WHO sip:carol@example.org - 1 0 0" in who
elif scenario == "late":
    ok = ok and any("m=video 0 " in o for o in offers)
    ok = ok and "connecting once more" not in errors and "is taken over RDP" in errors
elif scenario == "early":
    ok = ok and "the video has come, the screen goes over it" in errors
    ok = ok and not any("m=video 0 " in o or "a=inactive" in o for o in offers)
else:
    ok = ok and any("a=inactive" in o for o in offers)
    ok = ok and any("m=video 0 " in o for o in offers) == (scenario == "switch")
if not ok:
    sys.exit(f"Unexpected exchange ({run.returncode})\n{output}\n{errors[-9000:]}")
