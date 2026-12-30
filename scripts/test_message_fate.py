"""What the client says about a sent message against what became of it: sfb-smoke and a loopback-only fake server.

The server orders the client about with messages ("say one two", see --obey in portable/main.c),
answers in an awkward order and checks the marks and that nothing is sent twice."""
import base64
import os
import re
import socket
import subprocess
import sys

client, scenario = sys.argv[1:]
BOB = "sip:bob@partner.example" if scenario == "partner" else "sip:bob@example.org"
listener = socket.create_server(("127.0.0.1", 0))
listener.settimeout(10)
run = subprocess.Popen([client, "--watch", "3", "--obey", BOB[4:], "test@example.org", "127.0.0.1",
                        str(listener.getsockname()[1]), "tcp"], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       encoding="utf-8", env={**os.environ, "CHARSET": "UTF-8"})
sent = []       # (method, text, Call-ID) of every message that reached the server
buf = b""
orders = 0


def packet():
    """The next request or answer of the client: first line, headers, body. None when it is gone."""
    global buf
    while True:
        if b"\r\n\r\n" in buf:
            head, rest = buf.split(b"\r\n\r\n", 1)
            lines = head.decode().lstrip("\r\n").split("\r\n")
            fields = {k.lower(): v.strip() for k, v in (line.split(":", 1) for line in lines[1:] if ":" in line)}
            size = int(fields.get("content-length", 0))
            if len(rest) >= size:
                body, buf = rest[:size].decode(), rest[size:]
                if lines[0].startswith("MESSAGE "):
                    sent.append(("MESSAGE", body, fields["call-id"]))
                elif lines[0].startswith("INVITE ") and "ms-text-format" in fields:
                    text = re.search(r"ms-body=([^;\s]+)", fields["ms-text-format"])[1]
                    sent.append(("INVITE", base64.b64decode(text).decode(), fields["call-id"]))
                return lines[0], fields, body
        try:
            data = conn.recv(65536)
        except (ConnectionResetError, socket.timeout):
            data = b""
        if not data:
            return None
        buf += data


def answer(request, code="200 OK", extra=""):
    fields = dict(request[1])
    if "tag=" not in fields["to"]:
        fields["to"] += ";tag=bob"
    keep = "".join(f"{k}: {fields[k.lower()]}\r\n" for k in ("Via", "From", "To", "Call-ID", "CSeq"))
    conn.sendall(f"SIP/2.0 {code}\r\n{keep}Contact: <{BOB}>\r\n{extra}Content-Length: 0\r\n\r\n".encode())


def wait(method):
    """The next request with this method. The rest is answered as usual."""
    while True:
        got = packet()
        if not got:
            sys.exit(f"No {method}: {sent}\n{run.communicate()}")
        name = got[0].split()[0]
        if name == method:
            return got
        if name not in ("SIP/2.0", "ACK"):
            answer(got, extra="Expires: 3600\r\n" if name == "REGISTER" else "")


def request(method, call, body="", extra="", tags=("order", "test")):
    global orders
    orders += 1
    conn.sendall((f"{method} sip:test@example.org SIP/2.0\r\nVia: SIP/2.0/TCP 127.0.0.1;branch=z9hG4bK-{orders}\r\n"
                  f"From: <{BOB}>;tag={tags[0]}\r\nTo: <sip:test@example.org>{';tag=' + tags[1] if tags[1] else ''}\r\n"
                  f"Call-ID: {call}\r\nCSeq: {orders} {method}\r\nContact: <{BOB}>\r\n{extra}"
                  f"Content-Length: {len(body)}\r\n\r\n{body}").encode())


def order(text):
    request("MESSAGE", "orders@example.org", text, "Content-Type: text/plain; charset=UTF-8\r\n")


def bob_invites(extra=""):
    request("INVITE", "from-bob@example.org",
            "v=0\r\no=- 0 0 IN IP4 127.0.0.1\r\ns=session\r\nc=IN IP4 127.0.0.1\r\nt=0 0\r\nm=message 5060 sip null\r\n",
            "Content-Type: application/sdp\r\n" + extra, ("bobs", ""))


def open_chat():
    """A conversation; its first message goes in the INVITE and is accepted there."""
    order("say one")
    invite = wait("INVITE")
    answer(invite, extra="Supported: ms-text-format\r\n")
    return invite


conn, _ = listener.accept()
conn.settimeout(6)
register = wait("REGISTER")
answer(register, extra="Expires: 3600\r\n")
expected = ["ACCEPTED one"]
once = ["one", "two"]

if scenario in ("crossed", "crossed-text"):
    # Both write first: Bob's INVITE comes while ours is open.
    order("say one two")
    invite = wait("INVITE")
    bob_invites()
    order("say three")      # must not take "one" along: it is in the INVITE
    for text in ("two", "three"):
        message = wait("MESSAGE")
        assert message[2] == text and message[1]["call-id"] == "from-bob@example.org", message
        answer(message)
    taken = scenario == "crossed-text"
    answer(invite, extra="Supported: ms-text-format\r\n" if taken else "")
    ack = wait("ACK")
    assert ack[1]["call-id"] == invite[1]["call-id"] and "tag=bob" in ack[1]["to"], ack
    # What the INVITE did not carry goes into the conversation in use.
    if not taken:
        message = wait("MESSAGE")
        assert message[2] == "one" and message[1]["call-id"] == "from-bob@example.org" and "tag=bobs" in message[1]["to"], message
        answer(message)
    expected = ["ACCEPTED one", "ACCEPTED two", "ACCEPTED three"]
    once = ["one", "two", "three"]
    if not taken:
        sent.remove(("INVITE", "one", invite[1]["call-id"]))   # refused there, so sent once more on purpose
elif scenario == "reopened":
    # The conversation is dropped and opened again with the same Call-ID: a late
    # refusal of the old message must not end the new conversation.
    bob_invites()
    order("type")
    info = wait("INFO")
    order("say one")
    message = wait("MESSAGE")
    answer(info, "481 Call Leg/Transaction Does Not Exist")
    answer(wait("BYE"))
    order("say two")
    invite = wait("INVITE")
    assert invite[1]["call-id"] == message[1]["call-id"], invite
    answer(message, "481 Call Leg/Transaction Does Not Exist")
    answer(invite, extra="Supported: ms-text-format\r\n")
    order("say three")
    third = wait("MESSAGE")
    assert third[2] == "three", third
    answer(third)
    expected = ["UNDELIVERED one", "ACCEPTED two", "ACCEPTED three"]
    once.append("three")
elif scenario == "important":
    # "Priority: urgent" on what is sent as important, in the INVITE and in a MESSAGE, and only there.
    order("shout one")
    invite = wait("INVITE")
    assert invite[1].get("priority") == "urgent", invite
    answer(invite, extra="Supported: ms-text-format\r\n")
    order("shout two")
    message = wait("MESSAGE")
    assert message[1].get("priority") == "urgent", message
    answer(message)
    order("say three")
    message = wait("MESSAGE")
    assert "priority" not in message[1], message
    answer(message)
    plain = "Content-Type: text/plain; charset=UTF-8\r\n"
    request("MESSAGE", "orders@example.org", "fire", plain + "Priority: Urgent\r\n")
    request("MESSAGE", "orders@example.org", "calm", plain + "Priority: non-urgent\r\n")
    # Skype for Business gives it to the conversation: that is its first message.
    bob_invites("Priority: urgent\r\n")
    request("MESSAGE", "from-bob@example.org", "first", plain)
    request("MESSAGE", "from-bob@example.org", "second", plain)
    expected = ["ACCEPTED one", "ACCEPTED two", "ACCEPTED three"]
    once.append("three")
elif scenario == "devices":
    # The user has a phone too: Bob's conversation is accepted at once while the user is at the
    # computer, otherwise the phone may take it first (10 seconds, longer than this test).
    request("NOTIFY", "roaming@example.org",
            '<roamingData xmlns="http://schemas.microsoft.com/2006/09/sip/roaming-self">'
            '<categories xmlns="http://schemas.microsoft.com/2006/09/sip/categories" uri="sip:test@example.org">'
            + "".join(f'<category name="device" instance="{n}" publishTime="2026-12-30T00:00:00Z" container="2" version="1" '
                      'expireType="endpoint"/>' for n in (11, 22)) + "</categories></roamingData>",
            "Event: vnd-microsoft-roaming-self\r\nsubscription-state: active;expires=3600\r\n"
            "Content-Type: application/vnd-microsoft-roaming-self+xml\r\n")

    def reply(call):
        """What the client answers to Bob's INVITE within a second, None when it waits."""
        global orders
        orders += 1
        sdp = "v=0\r\no=- 0 0 IN IP4 127.0.0.1\r\ns=session\r\nc=IN IP4 127.0.0.1\r\nt=0 0\r\nm=message 5060 sip null\r\n"
        conn.sendall((f"INVITE sip:test@example.org SIP/2.0\r\nVia: SIP/2.0/TCP 127.0.0.1;branch=z9hG4bK-{call}\r\n"
                      f"From: <{BOB}>;tag={call}\r\nTo: <sip:test@example.org>\r\nCall-ID: {call}\r\nCSeq: 1 INVITE\r\n"
                      f"Contact: <{BOB}>\r\nContent-Type: application/sdp\r\nContent-Length: {len(sdp)}\r\n\r\n{sdp}").encode())
        conn.settimeout(0.7)
        found = None
        while not found and (got := packet()):
            if got[0].startswith("SIP/2.0 ") and (got[1]["call-id"], got[1]["cseq"]) == (call, "1 INVITE"):
                found = got[0]
            elif got[0].split()[0] not in ("SIP/2.0", "ACK") and "<publish " not in got[2]:
                answer(got)
        conn.settimeout(6)
        assert run.poll() is None, run.communicate()
        return found

    assert (got := reply("nobody")) is None, f"nobody at the computer: {got}"
    order("here")
    assert (got := reply("present")) == "SIP/2.0 200 OK", f"the user is here: {got}"
    order("gone")
    assert (got := reply("left")) is None, f"the user has left: {got}"
    expected, once = [], []
elif scenario == "refused":
    order("say one")
    answer(wait("INVITE"), "480 Temporarily Unavailable")
    order("say two")
    answer(wait("INVITE"), "408 Request Timeout")
    expected = ["UNDELIVERED one", "UNCONFIRMED two"]
elif scenario in ("forbidden", "partner"):
    # The reason is told as it is, not as "offline".
    codes = {"forbidden": ("403 Forbidden", "404 Not Found"), "partner": ("504 Server time-out", "403 Forbidden")}[scenario]
    for text, code in zip(("one", "two"), codes):
        order("say " + text)
        answer(wait("INVITE"), code)
    expected = ["UNDELIVERED one", "UNDELIVERED two"]
else:
    invite = open_chat()
    wait_for = "say two"
    if scenario == "bye":
        # Bob reads the message and closes the window: the end of the conversation overtakes the answer.
        order(wait_for)
        message = wait("MESSAGE")
        ours = re.search(r"tag=([^;]+)", message[1]["from"])[1]
        request("BYE", message[1]["call-id"], tags=("bob", ours))
        answer(message)
        order("say three")  # a new conversation, nothing repeated
        answer(wait("INVITE"), extra="Supported: ms-text-format\r\n")
        expected += ["ACCEPTED two", "ACCEPTED three"]
        once.append("three")
    elif scenario == "typing":
        # A refused typing notice says nothing about the message sent after it.
        order("type")
        info = wait("INFO")
        order(wait_for)
        message = wait("MESSAGE")
        answer(info, "481 Call Leg/Transaction Does Not Exist")
        answer(message)
        expected += ["ACCEPTED two"]
    elif scenario == "order":
        order("say two three")
        second, third = wait("MESSAGE"), wait("MESSAGE")
        answer(third)
        answer(second, "486 Busy Here")
        expected += ["ACCEPTED three", "UNDELIVERED two"]
        once.append("three")
    elif scenario == "replaced":
        # Bob's client starts the conversation anew before it answers.
        order(wait_for)
        message = wait("MESSAGE")
        bob_invites()
        answer(message)
        order("say three")
        third = wait("MESSAGE")
        assert third[1]["call-id"] == "from-bob@example.org", third
        answer(third)
        expected += ["ACCEPTED two", "ACCEPTED three"]
        once.append("three")
    elif scenario == "late":
        order(wait_for)
        message = wait("MESSAGE")
        for line in run.stdout:     # the client has stopped waiting
            print(line, end="")
            if line.startswith(("UNCONFIRMED", "UNDELIVERED")):
                break
        answer(message)
        expected = ["ACCEPTED two"]
    elif scenario == "silent":
        order(wait_for)
        wait("MESSAGE")
        expected += ["UNCONFIRMED two"]

while got := packet():
    name = got[0].split()[0]
    # Our status is of no interest here: publications stay unanswered.
    if name not in ("SIP/2.0", "ACK", "MESSAGE", "INVITE") and "<publish " not in got[2]:
        answer(got)
output, errors = run.communicate(timeout=5)
fates = [f"{line.split()[0]} {line.split()[-1]}" for line in output.splitlines()
         if line.startswith(("ACCEPTED", "UNCONFIRMED", "UNDELIVERED"))]
if scenario == "late" and not line.startswith("UNCONFIRMED"):
    sys.exit(f"A message without an answer is called undelivered: {line}")
if run.returncode or sorted(fates) != sorted(expected) or sorted(text for _, text, _ in sent) != sorted(once):
    sys.exit(f"Expected {expected} and {once} once each\nGot {fates} and {sent}\n({run.returncode}) {output}\n{errors[-4000:]}")
reasons = {"forbidden": ["does not allow messages to this person", "does not know this person"],
           "partner": ["has no connection with the person's organization", "does not allow messages to this person"]}
if scenario in reasons:
    got = [line for line in output.splitlines() if line.startswith("REASON")]
    if len(got) != 2 or not all(line.endswith(reason) for line, reason in zip(got, reasons[scenario])):
        sys.exit(f"Reasons: {got}\n{output}")
if scenario == "important":
    got = [f"{line.split()[0]} {line.split()[-1]}" for line in output.splitlines()
           if line.split()[-1:] and line.split()[-1] in ("fire", "calm", "first", "second")]
    if got != ["IMPORTANT fire", "IM calm", "IMPORTANT first", "IM second"]:
        sys.exit(f"Importance of incoming messages: {got}\n{output}")
print(fates)
