"""Adding a person to a direct call: AddPersonTest against a loopback-only fake server."""
import re
import socket
import subprocess
import sys
import threading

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
VIDEO = "\r\n".join(["m=video 50002 RTP/SAVP 122", "a=ice-ufrag:efgh", "a=ice-pwd:abcdefghijklmnopqrstuvwx",
                     "a=candidate:1 1 UDP 2130706431 192.0.2.1 50002 typ host",
                     "a=candidate:1 2 UDP 2130705918 192.0.2.1 50003 typ host", "a=rtcp:50003",
                     "a=crypto:1 AES_CM_128_HMAC_SHA1_80 inline:bB3DJ+Inp7wcXAFaDate34KfTUtjCZ9jTXmEDIVw|2^31",
                     "a=rtpmap:122 X-H264UC/90000", "a=fmtp:122 packetization-mode=1;mst-mode=NI-TC", "a=sendonly", ""])
LINK = "https://meet.example.org/test/NEW1"
CONFERENCE = (f'<Conferencing version="2.0"><focus-uri>{FOCUS}</focus-uri><subject/><im available="true"/>'
              '<audio available="true"/></Conferencing>')
# As Skype for Business Server 2015 writes it: the lock is in the view of the focus, the chat has its own.
ROSTER_VIEW = ('<conference-info xmlns="urn:ietf:params:xml:ns:conference-info" '
               'xmlns:msci="http://schemas.microsoft.com/rtc/2005/08/confinfoextensions" '
               f'entity="{FOCUS}" state="STATE">USERS<msci:conference-view>'
               f'<msci:entity-view entity="{FOCUS}"><msci:entity-state><msci:locked>LOCKED</msci:locked></msci:entity-state></msci:entity-view>'
               f'<msci:entity-view entity="{FOCUS.replace("focus", "chat")}"><msci:entity-state><msci:locked>false</msci:locked>'
               '<msci:media><entry label="chat"><type>chat</type></entry></msci:media></msci:entity-state></msci:entity-view>'
               '</msci:conference-view></conference-info>')
USERS = ('<users><user entity="sip:test@example.org" state="full"><roles><entry>presenter</entry></roles>'
         '<endpoint entity="{ME}" msci:session-type="focus"><status>connected</status></endpoint></user>'
         '<user entity="sip:Anna@example.org" state="full"><roles><entry>attendee</entry></roles>'
         '<endpoint entity="{ANNA}" msci:session-type="audio-video"><status>connected</status>'
         '<media id="5"><type>audio</type><status>sendrecv</status></media></endpoint></user></users>')
# A file offered to us, as Lync 2013 does it.
OFFER = "\r\n".join(["--part", "Content-Type: application/ms-filetransfer+xml", "",
                     '<request xmlns="http://schemas.microsoft.com/rtc/2009/05/filetransfer" requestId="1"><publishFile>'
                     '<fileInfo><id>{F}</id><name>photo.png</name><size>100</size></fileInfo></publishFile></request>',
                     "--part", "Content-Type: application/sdp", "",
                     SDP.replace("m=audio 50000 RTP/AVP 0", "m=data 50000 RTP/AVP 127").replace("rtpmap:0 PCMU/8000", "rtpmap:127 x-data/90000"),
                     "--part--", ""])
seen, videos, answers, direct, focus, microphone, managed, planned = [], [], [], {}, {}, [], [], []


def notify(conn, info):
    """The meeting has changed."""
    focus["cseq"] = str(int(focus["cseq"].split()[0]) + 1)
    conn.sendall(("NOTIFY sip:test@example.org SIP/2.0\r\nVia: SIP/2.0/TCP 127.0.0.1;branch=z9hG4bK-mic\r\n"
                  f"From: {focus['to']}\r\nTo: {focus['from']}\r\nCall-ID: {focus['call-id']}\r\nCSeq: {focus['cseq']} NOTIFY\r\n"
                  "Event: conference\r\nsubscription-state: active;expires=3600\r\n"
                  "Content-Type: application/conference-info+xml\r\n"
                  f"Content-Length: {len(info)}\r\n\r\n{info}").encode())


def tell_microphone(conn, state):
    """The roster of the meeting: the user is there with this device and with another one."""
    def device(entity, epid, media, filter_):
        return (f'<endpoint entity="{{{entity}}}" p7:session-type="audio-video" p7:endpoint-uri="sip:test@example.org;opaque=user:epid:{epid};gruu">'
                f'<status>connected</status><media id="{media}"><type>audio</type><status>sendrecv</status>'
                f'<p7:media-ingress-filter>\n{filter_}\n</p7:media-ingress-filter></media></endpoint>')
    info = ('<conference-info xmlns="urn:ietf:params:xml:ns:conference-info" '
            'xmlns:p7="http://schemas.microsoft.com/rtc/2005/08/confinfoextensions" '
            f'entity="{FOCUS}" state="partial"><users><user entity="sip:test@example.org" state="full">'
            f'{device("OURS", "OursAA", 3, state)}{device("OTHER", "OtherAA", 9, "unblock")}</user></users></conference-info>')
    notify(conn, info)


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
        if scenario == "file-late" and fields["cseq"] == "1 INVITE":
            seen.append(first.split()[1])
        if fields["cseq"] == "7 INVITE" and first.split()[1] != "180":
            answers.append((first.split()[1], re.findall(r"m=(\w+) [1-9]", body), body.count("a=candidate")))
        return
    method, uri = first.split()[:2]
    if method == "INVITE" and uri.startswith("sip:anna") and "<Conferencing" not in body:
        direct.update(fields)
    if method == "ACK" and scenario == "follow" and "app:conf:audio-video" in uri:
        # Their client sees us in the conference and ends the direct call.
        bye = ("BYE sip:test@example.org SIP/2.0\r\nVia: SIP/2.0/TCP 127.0.0.1;branch=z9hG4bK-bye\r\n"
               f"From: {direct['to']}\r\nTo: {direct['from']}\r\nCall-ID: {direct['call-id']}\r\nCSeq: 9 BYE\r\n"
               "Content-Length: 0\r\n\r\n").encode()
        threading.Timer(1, conn.sendall, [bye]).start()
        return
    if method == "ACK" and scenario.startswith("follow") and uri.startswith("sip:anna") and "invited" not in seen:
        # The person called adds somebody from their side: their client moves the call to a conference.
        seen.append("invited")
        conn.sendall(("INVITE sip:test@example.org SIP/2.0\r\nVia: SIP/2.0/TCP 127.0.0.1;branch=z9hG4bK-invite\r\n"
                      "From: \"Anna\"<sip:anna@example.org>;tag=anna;epid=1\r\nTo: <sip:test@example.org>\r\n"
                      "Call-ID: invitation\r\nCSeq: 1 INVITE\r\nContact: <sip:anna@example.org>\r\n"
                      "Content-Type: application/ms-conf-invite+xml\r\n"
                      f"Content-Length: {len(CONFERENCE)}\r\n\r\n{CONFERENCE}").encode())
        return
    if method == "ACK" and scenario == "microphone" and "app:conf:audio-video" in uri:
        tell_microphone(conn, "unblock")
        return
    code, extra, reply = "200 OK", "", ""
    if scenario == "meet-manage" and method == "INFO":
        managed.append(body)
        extra = "Content-Type: application/cccp+xml\r\n"
        reply = f'<response xmlns="urn:ietf:params:xml:ns:cccp" code="{"unauthorized" if "<deleteUser" in body else "success"}"/>'
        if "<modifyConferenceLock" in body:
            threading.Timer(.2, notify, [conn, ROSTER_VIEW.replace("LOCKED", "true").replace("USERS", "").replace("STATE", "partial")]).start()
    elif "<modifyEndpointMedia" in body:
        keys = re.search(r'endpointEntity="{(\w+)}" mediaId="(\d+)"', body).groups()
        state = re.search(r"<media-ingress-filter[^>]*>(\w+)<", body)[1]
        microphone.append((*keys, state))
        turn = len(microphone)
        # the fourth is refused, as in a meeting where the attendees may not speak
        extra = "Content-Type: application/cccp+xml\r\n"
        reply = f'<response xmlns="urn:ietf:params:xml:ns:cccp" code="{"unauthorized" if turn == 4 else "success"}"/>'
        if turn < 4:
            threading.Timer(.2, tell_microphone, [conn, state]).start()
        if turn == 2:   # a presenter turns it off, and on again
            threading.Timer(.9, tell_microphone, [conn, "block"]).start()
            threading.Timer(1.3, tell_microphone, [conn, "unblock"]).start()
    # Their client offers something in the middle of the call; "cross" is while an offer of ours is on its way.
    crossing = scenario.startswith("cross") and method == "INVITE" and "m=video" in body and "theirs" not in seen
    if crossing or scenario == "theirs" and method == "INFO":
        seen.append("theirs")
        offer = SDP if scenario == "cross-hold" else SDP + VIDEO
        conn.sendall(("INVITE sip:test@example.org SIP/2.0\r\nVia: SIP/2.0/TCP 127.0.0.1;branch=z9hG4bK-theirs\r\n"
                      f"From: {fields['to']}\r\nTo: {fields['from']}\r\nCall-ID: {fields['call-id']}\r\nCSeq: 7 INVITE\r\n"
                      f"Contact: <{uri}>\r\nContent-Type: application/sdp\r\nContent-Length: {len(offer)}\r\n\r\n{offer}").encode())
    if method == "REGISTER":
        extra = "Expires: 3600\r\n"
        if scenario == "file-late" and "offered" not in seen:
            seen.append("offered")
            threading.Timer(.7, conn.sendall, [(
                "INVITE sip:test@example.org SIP/2.0\r\nVia: SIP/2.0/TCP 127.0.0.1;branch=z9hG4bK-file\r\n"
                "From: \"Anna\"<sip:anna@example.org>;tag=anna;epid=1\r\nTo: <sip:test@example.org>\r\n"
                "Call-ID: file\r\nCSeq: 1 INVITE\r\nContact: <sip:anna@example.org>\r\n"
                "Content-Type: multipart/mixed;boundary=\"part\"\r\n"
                f"Content-Length: {len(OFFER)}\r\n\r\n{OFFER}").encode()]).start()
    elif method == "SERVICE" and "<addConference" in body:
        seen.append("create")
        planned.append(body)
        if scenario == "plan-failed":   # [MS-CONFPRO] 4.1: the reason is in the answer
            code, extra = "403 maxConferencesExceeded", "Content-Type: application/cccp+xml\r\n"
            reply = '<response xmlns="urn:ietf:params:xml:ns:cccp" code="failure"><addConference reason="maxConferencesExceeded"/></response>'
        elif scenario in ("meet-refused", "plan-refused"):
            code, extra = "403 Forbidden", 'ms-diagnostics: 3000;reason="No more meetings"\r\n'
        elif scenario == "meet-failed":
            extra = "Content-Type: application/cccp+xml\r\n"
            reply = '<response xmlns="urn:ietf:params:xml:ns:cccp" code="failure"/>'
        else:
            extra = "Content-Type: application/cccp+xml\r\n"
            reply = ('<response xmlns="urn:ietf:params:xml:ns:cccp" code="success"><addConference>'
                     f'<conference-info xmlns="urn:ietf:params:xml:ns:conference-info" entity="{FOCUS}"/></addConference></response>')
    elif method == "INVITE" and "app:conf:focus:" in uri and scenario == "plan-lost":
        seen.append("focus")
        code, extra = "404 Not Found", 'ms-diagnostics: 3000;reason="Conference does not exist"\r\n'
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
            if "m=video" in body:
                videos.append(body[body.index("m=video"):])
                reply += VIDEO if scenario == "camera" else VIDEO.replace("sendonly", "recvonly") if scenario == "camera-off" else "m=video 0 RTP/SAVP 122\r\n"
    elif method == "INVITE" and "<Conferencing" in body:
        assert FOCUS in body and '<audio available="true"/>' in body, body
        who = re.search(r"sip:(\w+)@", uri)[1]
        seen.append("invite " + who)
        if who == "boris":
            code = "603 Decline"
    elif method == "INVITE" and scenario.startswith("file"):
        assert "publishFile" in body and "m=data" in body, body
        seen.append("file")
        code = "603 Decline" if scenario == "file-declined" else "408 Request Timeout"
    elif method == "INVITE":
        seen.append("video" if "m=video" in body else "direct")
        extra, reply = "Content-Type: application/sdp\r\n", SDP + (VIDEO if "m=video" in body else "")
        if crossing:
            code, extra, reply = "491 Request Pending", 'ms-client-diagnostics: 52102;reason="Currently process an outgoing invite"\r\n', ""
    elif method == "BYE":
        seen.append("bye " + ("focus" if "focus" in uri else "conference" if "audio-video" in uri else "direct"))
    elif method == "SUBSCRIBE" and "app:conf:focus:" in uri and fields.get("expires") != "0":
        seen.append("subscribe")
        focus.update(fields)
    elif method not in ("SUBSCRIBE", "INFO"):
        return
    if "tag=" not in fields["to"]:
        fields["to"] += ";tag=server"
        if focus.get("call-id") == fields["call-id"]:
            focus["to"] = fields["to"]
    keep = "".join(f"{k}: {fields[k.lower()]}\r\n" for k in ("Via", "From", "To", "Call-ID", "CSeq"))
    conn.sendall((f"SIP/2.0 {code}\r\n{keep}Contact: <{uri}>\r\n{extra}Content-Length: {len(reply)}\r\n\r\n{reply}").encode())
    if seen and seen[-1] == "subscribe" and method == "SUBSCRIBE":
        # The conversation opens: the client is told who is in it.
        info = (f'<conference-info xmlns="urn:ietf:params:xml:ns:conference-info" entity="{FOCUS}" state="full" version="1">'
                f'<conference-description><join-url>{LINK}</join-url></conference-description></conference-info>')
        if scenario == "plan-linkless":
            info = info.replace(f"<join-url>{LINK}</join-url>", "")
        if scenario == "meet-manage":
            info = ROSTER_VIEW.replace("LOCKED", "false").replace("USERS", USERS).replace("STATE", "full")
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
    ok = ok and "LINK " + LINK in lines   # the web address of the meeting, to be copied
elif scenario in ("meet", "meet-silent"):
    # A new meeting: we are in it alone, and nobody is invited or called.
    ok = ok and seen.count("create") == 1 and lines.count("CHAT open") == 1 and "LINK " + LINK in lines
    ok = ok and ("audio" in seen) == (scenario == "meet") and not errors_shown
    ok = ok and "direct" not in seen and not any(s.startswith("invite") for s in seen)
elif scenario == "meet-manage":
    # Each request names the person as the server does; the refused one is told, somebody who is not there is not asked for.
    kinds = [re.search(r"<(modify\w+|deleteUser)", body)[1] for body in managed]
    ok = ok and kinds == ["modifyEndpointMedia", "modifyUserRoles", "modifyUserRoles", "deleteUser", "modifyConferenceLock"]
    ok = ok and all('userEntity="sip:Anna@example.org"' in body for body in managed[:4])
    ok = ok and 'endpointEntity="{ANNA}" mediaId="5"' in managed[0] and ">block<" in managed[0]
    ok = ok and [re.search(r"<entry>(\w+)<", body)[1] for body in managed[1:3]] == ["presenter", "attendee"]
    ok = ok and "<locked>true</locked>" in managed[4]
    ok = ok and [line for line in lines if line.startswith("LOCKED")] == ["LOCKED 0", "LOCKED 1"]
    ok = ok and "ROLE sip:test@example.org 1" in lines and "ROLE sip:Anna@example.org 0" in lines
    ok = ok and errors_shown == ["ERROR The meeting was not changed: You are not allowed to do this in the meeting."]
elif scenario.startswith("file"):
    # A file nobody took: its row has the reason, and there is no error of a call beside it.
    told = [line for line in lines if line.startswith("FILE")]
    ok = ok and not errors_shown and not any(line.startswith("CALL") for line in lines)
    ok = ok and told == {
        "file-declined": ["FILE 2 -", "FILE 6 The other person declined the file", "FILE 7 -"],
        "file-silent": ["FILE 2 -", "FILE 5 The other person did not accept the file. Try sending it again", "FILE 7 -"],
        "file-late": ["FILE 1 -", "FILE 6 The time to accept the file has run out", "FILE 7 -"]}[scenario]
    ok = ok and [s for s in seen if s != "180"] == (["offered", "408"] if scenario == "file-late" else ["file"])
elif scenario.startswith("plan"):
    # A meeting for later: we enter it only for its address and leave, with no chat, call or error for the user.
    result = {"plan": f"{FOCUS} {LINK} -", "plan-linkless": f"{FOCUS} - -", "plan-refused": "- - No more meetings",
              "plan-failed": "- - maxConferencesExceeded", "plan-lost": "- - Conference does not exist"}[scenario]
    ok = ok and [line for line in lines if line.startswith("PLANNED")] == ["PLANNED 7 " + result]
    ok = ok and seen == {"plan-refused": ["create"], "plan-failed": ["create"],
                         "plan-lost": ["create", "focus"]}.get(scenario, ["create", "focus", "subscribe", "bye focus"])
    ok = ok and not any(line.startswith("CHAT") for line in lines) and not errors_shown
    ok = ok and "<ci:subject>A&amp;B &lt;100%s&gt;</ci:subject>" in planned[0]
    ok = ok and "<msci:expiry-time>2026-01-01T00:00:00Z</msci:expiry-time>" in planned[0]
elif scenario in ("meet-refused", "meet-failed"):
    reason = "No more meetings" if scenario == "meet-refused" else "no reason given"
    ok = ok and seen == ["create"] and errors_shown == ["ERROR Could not start the meeting: " + reason]
    ok = ok and "CHAT open" not in lines
elif scenario == "refuse":
    ok = ok and "KEPT" in lines and errors_shown == [refused] and "audio" in seen
    ok = ok and "bye direct" not in seen and not any(s.startswith("invite") for s in seen)
    ok = ok and "CALL sip:anna@example.org 5" not in lines
    ok = ok and lines.count("CHAT open") == lines.count("CHAT closed")
elif scenario.startswith("follow"):
    # Our audio joins the conference beside the direct call. They end that call, we do it only if they do not
    # ("follow-late"); whom to invite is their business.
    calls = [s for s in seen if s in ("direct", "invited", "audio", "bye direct") or s.startswith("invite ")]
    ok = ok and calls == ["direct", "invited", "audio"] + ["bye direct"] * (scenario == "follow-late")
    ok = ok and "create" not in seen and "REPLACED" in lines and not errors_shown
elif scenario in ("cross", "cross-hold", "theirs"):
    # Offers that cross do not end the call. Theirs is answered, with our video if they offer one; ours is
    # made again only if they have not heard of our video yet.
    ok = ok and "KEPT" in lines and not errors_shown and not any(s.startswith("bye") for s in seen)
    ok = ok and [(code, media) for code, media, _ in answers] == [("200", ["audio"] if scenario == "cross-hold" else ["audio", "video"])]
    ok = ok and answers[0][2] > 0 and seen.count("video") == {"cross": 1, "cross-hold": 2, "theirs": 0}[scenario]
elif scenario == "record":
    # The end of the call ends the recording, and the file is whole before the call is gone.
    told = [line for line in lines if line.startswith("RECORDING") or line.endswith(" 5")]
    ok = ok and told == ["RECORDING 0 failed", "RECORDING 1 well", "RECORDING 0 well", "CALL sip:anna@example.org 5"]
elif scenario == "microphone":
    # Muted before the conference; on, off and on at once; off again after a presenter had it off and on; refused.
    ok = ok and microphone == [("OURS", "3", state) for state in ("block", "unblock", "block", "unblock")]
    ok = ok and [line for line in lines if line.startswith("MUTED")] == ["MUTED 0", "MUTED 1"]
elif scenario.startswith("camera"):
    # Offered to the conference as Skype for Business does it; while we only look, the others see no camera of ours.
    taken = scenario != "camera-refused"
    # Their camera is off: said once, so that its last picture goes.
    ok = ok and [line for line in lines if line.startswith("CAMERA")] == (["CAMERA 0"] if scenario == "camera-off" else [])
    ok = ok and [line for line in lines if line.startswith("VIDEO")] == ["VIDEO 1 0" if taken else "VIDEO 0 1"]
    ok = ok and ["a=recvonly" in v for v in videos] == ([True, False] if taken else [True])
    ok = ok and all(re.match(r"m=video \d+ RTP/SAVP 122\r\n", v) and "mst-mode=NI-TC" in v and "a=crypto:" in v for v in videos)
    ok = ok and "bye conference" not in seen
else:
    # The call was ended while the conference was being made: no trace of it is left.
    ok = ok and "bye direct" in seen and not errors_shown and not any(s.startswith("invite") for s in seen)
    ok = ok and "CALL conference 3" not in lines
if not ok:
    sys.exit(f"Unexpected exchange ({run.returncode})\n{seen}\n{microphone}\n{videos}\n{answers}\n{managed}\n{output}\n{errors[-6000:]}")
