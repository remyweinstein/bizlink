"""Privacy levels (relationships): sfb-smoke and a loopback-only fake server.

The server gives the levels as Skype for Business does, orders changes with a message
("access who 300", see --obey in portable/main.c), and accepts or refuses them."""
import os
import re
import socket
import subprocess
import sys

client = sys.argv[1]
listener = socket.create_server(("127.0.0.1", 0))
listener.settimeout(10)
run = subprocess.Popen([client, "--watch", "3", "--obey", "boss@example.org", "test@example.org", "127.0.0.1",
                        str(listener.getsockname()[1]), "tcp"], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       encoding="utf-8", env={**os.environ, "CHARSET": "UTF-8"})
buf = b""
sent = 0
subscribed = 0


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
                buf = rest[size:]
                return lines[0], fields, rest[:size].decode()
        try:
            data = conn.recv(65536)
        except (ConnectionResetError, socket.timeout):
            data = b""
        if not data:
            return None
        buf += data


def answer(request, code="200 OK", extra=""):
    keep = "".join(f"{k}: {request[1][k.lower()]}\r\n" for k in ("Via", "From", "To", "Call-ID", "CSeq"))
    conn.sendall(f"SIP/2.0 {code}\r\n{keep}{extra}Content-Length: 0\r\n\r\n".encode())


def request(method, call, body, extra):
    global sent
    sent += 1
    conn.sendall((f"{method} sip:test@example.org SIP/2.0\r\nVia: SIP/2.0/TCP 127.0.0.1;branch=z9hG4bK-{sent}\r\n"
                  f"From: <sip:boss@example.org>;tag=boss\r\nTo: <sip:test@example.org>;tag=test\r\n"
                  f"Call-ID: {call}@example.org\r\nCSeq: {sent} {method}\r\n{extra}"
                  f"Content-Length: {len(body)}\r\n\r\n{body}").encode())


def order(text):
    request("MESSAGE", "orders", text, "Content-Type: text/plain; charset=UTF-8\r\n")


def levels(*containers):
    """The server tells who is in which container."""
    request("NOTIFY", "roaming",
            '<roamingData xmlns="http://schemas.microsoft.com/2006/09/sip/roaming-self">'
            '<containers xmlns="http://schemas.microsoft.com/2006/09/sip/container-management">'
            + "".join(f'<container id="{number}" version="{version}">' + "".join(
                f'<member type="{kind}"' + (f' value="{who}"' if who else "") + "/>" for kind, who in members)
                + "</container>" for number, version, members in containers) + "</containers></roamingData>",
            "Event: vnd-microsoft-roaming-self\r\nsubscription-state: active;expires=3600\r\n"
            "Content-Type: application/vnd-microsoft-roaming-self+xml\r\n")


def change():
    """The next request to change the levels, its operations as (container, version, action, person)."""
    global subscribed
    while True:
        got = packet()
        if not got:
            sys.exit(f"No change of levels\n{run.communicate()}")
        if got[0].startswith("SERVICE ") and "<setContainerMembers" in got[2]:
            return got, re.findall(r'<container id="(\d+)" version="(\d+)"><member action="(\w+)" type="user" value="([^"]+)"/>', got[2])
        rest(got)


def rest(got):
    global subscribed
    name = got[0].split()[0]
    if name == "SUBSCRIBE" and "vnd-microsoft-roaming-self" in got[1].get("event", ""):
        subscribed += 1
    # Our status is of no interest here: publications stay unanswered.
    if name not in ("SIP/2.0", "ACK") and "<publish " not in got[2]:
        answer(got, extra="Expires: 3600\r\nSupported: msrtc-event-categories\r\n" if name == "REGISTER" else "")


conn, _ = listener.accept()
conn.settimeout(6)
while True:
    got = packet()
    if not got:
        sys.exit(f"No REGISTER\n{run.communicate()}")
    rest(got)
    if got[0].startswith("REGISTER"):
        break

COMPANY = [("sameEnterprise", ""), ("user", "ann@example.org")]
levels((32000, 0, [("user", "rude@other.org")]), (400, 0, []), (300, 4, []), (200, 7, COMPANY), (100, 2, [("federated", "")]))

# Two changes at once: the second waits for the answer to the first and names the new version.
order("access ann@example.org 300 bob@example.org 300")
got, asked = change()
assert sorted(asked) == [("200", "7", "remove", "ann@example.org"), ("300", "4", "add", "ann@example.org")], asked
answer(got)
got, asked = change()
assert asked == [("300", "5", "add", "bob@example.org")], asked
answer(got)

# The server's own notice comes before the answer: it is not counted twice.
order("access bob@example.org 32000")
got, asked = change()
assert sorted(asked) == [("300", "6", "remove", "bob@example.org"), ("32000", "0", "add", "bob@example.org")], asked
levels((300, 7, [("user", "ann@example.org")]), (32000, 1, [("user", "rude@other.org"), ("user", "bob@example.org")]))
answer(got)

# Back to what the organization has; people of other organizations are external.
order("access bob@example.org -1 rude@other.org -1")
got, asked = change()
assert asked == [("32000", "1", "remove", "bob@example.org")], asked
answer(got)
got, asked = change()
assert asked == [("32000", "2", "remove", "rude@other.org")], asked
answer(got)

# Refused: the level stays. A conflict: the levels are asked for anew.
order("access ann@example.org 400")
got, asked = change()
assert sorted(asked) == [("300", "7", "remove", "ann@example.org"), ("400", "0", "add", "ann@example.org")], asked
answer(got, "403 Forbidden")
before = subscribed
order("access ann@example.org 400")
got, _ = change()
answer(got, "409 Conflict")
# Automatic already: nothing is sent.
order("access new@example.org -1")

while got := packet():
    if "<setContainerMembers" in got[2]:
        sys.exit(f"A needless change: {got[2]}")
    rest(got)
output, errors = run.communicate(timeout=5)
told = [line for line in output.splitlines() if line.startswith(("ACCESS", "PROBLEM"))]
history = {}
for line in told:
    if line.startswith("ACCESS"):
        _, who, level = line.split(" ", 2)
        if history.setdefault(who, [level])[-1] != level:
            history[who].append(level)
expected = {"ann@example.org": ["200", "300"],
            "bob@example.org": ["300", "32000", "200 automatic"],
            "rude@other.org": ["32000", "100 automatic"],
            "new@example.org": ["200 automatic"], "-": ["0"]}
problems = [line for line in told if line.startswith("PROBLEM")]
if run.returncode or history != expected or subscribed != before + 1 or len(problems) != 2 \
        or "403 Forbidden" not in problems[0] or "another device" not in problems[1]:
    sys.exit(f"Got {history}\n{problems} {before}->{subscribed}\n({run.returncode}) {output}\n{errors[-4000:]}")
print("\n".join(told))
