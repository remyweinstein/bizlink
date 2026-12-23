#!/usr/bin/env python3
# GPLv2+
"""Signs the real client in with a Kerberos ticket: a KDC of its own and a fake
registrar, both on this computer.

  test_kerberos.py CLIENT ACCEPTOR SCENARIO

  accept   the server takes the ticket, and it is of the right person and service
  refuse   the server refuses it and offers nothing else: a clear error, no NTLM
  ntlm     the server offers only NTLM: a clear error, nothing is sent
  http     the header for Exchange is made with the ticket and accepted
  missing  there is no ticket: told at once, without a connection
"""
import os
import pathlib
import re
import shutil
import socket
import subprocess
import sys
import tempfile

client, acceptor, scenario = sys.argv[1:]
REALM = "TEST.BIZLINK"
# Homebrew's first: macOS has a kadmin.local of its own that does not know this KDC
places = ["/opt/homebrew/opt/krb5/sbin", "/opt/homebrew/opt/krb5/bin", "/usr/local/opt/krb5/sbin",
          "/usr/local/opt/krb5/bin", *os.environ["PATH"].split(os.pathsep), "/usr/sbin"]


def tool(name):
    """A program of MIT Kerberos, or the test is skipped."""
    found = shutil.which(name, path=os.pathsep.join(places))
    if not found:
        print("SKIP: no", name)
        sys.exit(77)
    return found


def free_port():
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        return probe.getsockname()[1]


def registrar(listener, env):
    """Answers the client as Skype for Business Server does. Returns what it saw."""
    seen = []
    listener.settimeout(10)
    conn, _ = listener.accept()
    conn.settimeout(10)
    offer = "NTLM" if scenario == "ntlm" else "Kerberos"
    data = b""
    with conn:
        while len(seen) < 6:
            try:
                part = conn.recv(65536)
            except (ConnectionResetError, socket.timeout):
                break
            if not part:
                break
            data += part
            while b"\r\n\r\n" in data:
                head, data = data.split(b"\r\n\r\n", 1)
                lines = head.decode().split("\r\n")
                header = {k.lower(): v.strip() for k, v in (l.split(":", 1) for l in lines[1:] if ":" in l)}
                data = data[int(header.get("content-length", 0)):]
                if not lines[0].startswith("REGISTER"):
                    continue
                sent = header.get("authorization", "")
                token = re.search(r'gssapi-data="([^"]+)"', sent)
                verdict = ""
                if token and sent.startswith("Kerberos "):
                    verdict = subprocess.run([acceptor], input=token[1] + "\n", env=env, text=True,
                                             capture_output=True, timeout=10).stdout.strip()
                seen.append((sent.split(" ")[0], verdict))
                same = "".join(f"{k}: {header[k.lower()]}\r\n" for k in ("Via", "From", "To", "Call-ID", "CSeq"))
                if verdict.startswith("OK") and scenario == "accept":
                    answer = "SIP/2.0 200 OK\r\n" + same + "Expires: 3600\r\n"
                else:
                    answer = ("SIP/2.0 401 Unauthorized\r\n" + same + f'WWW-Authenticate: {offer} '
                              'realm="SIP Communications Service", targetname="sip/localhost", version=4\r\n')
                conn.sendall((answer + "Content-Length: 0\r\n\r\n").encode())
    return seen


# qualify_shortname: else "localhost" gets the DNS search domain of this computer
with tempfile.TemporaryDirectory() as folder:
    home = pathlib.Path(folder)
    kdc_port = free_port()
    (home / "krb5.conf").write_text(f"""[libdefaults]
 default_realm = {REALM}
 dns_lookup_kdc = false
 dns_lookup_realm = false
 dns_canonicalize_hostname = false
 qualify_shortname = ""
 rdns = false
[realms]
 {REALM} = {{
  kdc = 127.0.0.1:{kdc_port}
 }}
[domain_realm]
 localhost = {REALM}
""")
    (home / "kdc.conf").write_text(f"""[kdcdefaults]
 kdc_listen = 127.0.0.1:{kdc_port}
 kdc_tcp_listen = 127.0.0.1:{kdc_port}
[realms]
 {REALM} = {{
  database_name = {home}/principal
  key_stash_file = {home}/stash
  acl_file = {home}/acl
 }}
[logging]
 kdc = FILE:{home}/kdc.log
""")
    env = {**os.environ, "KRB5_CONFIG": f"{home}/krb5.conf", "KRB5_KDC_PROFILE": f"{home}/kdc.conf",
           "KRB5CCNAME": f"FILE:{home}/tickets", "KRB5_KTNAME": f"FILE:{home}/keytab",
           "KRB5RCACHETYPE": "none", "KRB5RCACHENAME": "none:", "CHARSET": "UTF-8"}

    def run(*command, **more):
        subprocess.run([str(c) for c in command], env=env, check=True, stdout=subprocess.DEVNULL, timeout=30, **more)

    kadmin = tool("kadmin.local")
    run(tool("kdb5_util"), "create", "-s", "-r", REALM, "-P", "master")
    run(kadmin, "-r", REALM, "-q", "addprinc -pw local-test anna")
    for service in ("sip", "HTTP"):
        run(kadmin, "-r", REALM, "-q", f"addprinc -randkey {service}/localhost")
        run(kadmin, "-r", REALM, "-q", f"ktadd -k {home}/keytab {service}/localhost")
    kdc = subprocess.Popen([tool("krb5kdc"), "-n", "-r", REALM], env=env,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        if scenario != "missing":
            for attempt in range(20):   # until the KDC listens
                done = subprocess.run([tool("kinit"), "-c", f"FILE:{home}/tickets", f"anna@{REALM}"],
                                      input="local-test\n", env=env, text=True, capture_output=True)
                if not done.returncode:
                    break
                try:
                    kdc.wait(0.2)
                except subprocess.TimeoutExpired:
                    pass
            else:
                sys.exit("kinit: " + done.stderr)
        if scenario == "http":
            header = subprocess.run([acceptor, "--header", "localhost"], env=env, text=True,
                                    capture_output=True, timeout=10).stdout.strip()
            verdict = subprocess.run([acceptor], input=header.removeprefix("Negotiate ") + "\n", env=env,
                                     text=True, capture_output=True, timeout=10).stdout.strip()
            if not header.startswith("Negotiate ") or verdict != f"OK anna@{REALM} HTTP/localhost@{REALM}":
                sys.exit(f"Unexpected header: {header[:40]}\n{verdict}")
            sys.exit(0)
        with socket.create_server(("127.0.0.1", 0)) as listener:
            process = subprocess.Popen([client, "--kerberos", "test@example.org", "127.0.0.1",
                                        str(listener.getsockname()[1]), "tcp"], env=env, text=True,
                                       encoding="utf-8", stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            seen = [] if scenario == "missing" else registrar(listener, env)
            out, err = process.communicate(timeout=20)
    finally:
        kdc.kill()
        kdc.wait()

code = process.returncode
ticket = f"OK anna@{REALM} sip/localhost@{REALM}"
schemes = [scheme for scheme, _ in seen if scheme]
good = {
    "accept": code == 0 and "CONNECTED sip:test@example.org" in out and ("Kerberos", ticket) in seen,
    "refuse": code == 3 and "did not accept the Kerberos" in out + err and ("Kerberos", ticket) in seen,
    "ntlm": code == 3 and "did not accept the Kerberos" in out + err and not schemes,
    "missing": code == 1 and "No valid Kerberos ticket" in err,
}[scenario] and "NTLM" not in schemes
if not good:
    sys.exit(f"Unexpected sign-in ({code})\n{seen}\n{out}{err}")
print(seen)
