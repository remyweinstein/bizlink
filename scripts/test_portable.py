"""Check the real client against a loopback-only fake registrar."""
from pathlib import Path
import os
import subprocess
import sys

client, scenario = sys.argv[1:]
accept = scenario != "reject"
message = scenario == "message"
status = scenario in ("status", "idle")
flags = ["--accept", "--message"] if message else ["--accept", "--message", "--" + scenario] if status else ["--" + scenario]
monitor = ["--watch", "1", "--react", "react@example.org", "--probe", "quiet@example.org,linuxref@example.org,mobile@example.org",
                                                    "--poll", "near@example.org,far@example.org,gone@example.org,idle@example.org"] if message else ["--watch", "1", "--idle"] if scenario == "idle" else ["--watch", "1"] if status else []
expected_code, expected_text = (0, "CONNECTED sip:test@example.org") if accept else (3, "ERROR ")
server = Path(__file__).with_name("fake_sip_server.py")
with subprocess.Popen([sys.executable, str(server), "0", *flags], stdout=subprocess.PIPE,
                      text=True) as registrar:
    try:
        port = registrar.stdout.readline().split()[1]
        run = subprocess.run([client, *monitor, "test@example.org", "127.0.0.1", port, "tcp"],
                             capture_output=True, encoding="utf-8", timeout=10,
                             # GLib prints in this charset whatever the locale is: emoji survive a C locale
                             env={**os.environ, "CHARSET": "UTF-8"})
        output, _ = registrar.communicate(timeout=3)
    finally:
        if registrar.poll() is None:
            registrar.kill()
    if (registrar.returncode or run.returncode != expected_code or expected_text not in run.stdout
            or output.count("REQ> REGISTER sip:example.org SIP/2.0") != (1 if message or status else 2)
            or (not message and not status and "NTLM response" not in output)
            or (status and ("Status kept" if scenario == "status" else "Idle told") not in output)
            or (message and ("IM sip:sender@example.org Local message" not in run.stdout
                             or "incoming=1" not in run.stdout
                             or output.count("REACTION") != 1
                             or output.count("EDIT") != 1
                             or "EDIT sip:react@example.org 1 2 \n" not in run.stdout
                             or "EDIT sip:react@example.org 0 2 0JTQsAo8Yj4=" not in run.stdout
                             or "CONFIRMED sip:react@example.org ❤️" not in run.stdout
                             or "REACTION sip:react@example.org 👍" not in run.stdout
                             or "CLIENT sip:sender@example.org BizLink" not in run.stdout
                             or "CLIENT sip:quiet@example.org SkyWork" not in run.stdout
                             or "CLIENT sip:linuxref@example.org SkyWork" not in run.stdout
                             or "CLIENT sip:mobile@example.org Skype-phone\n" not in run.stdout
                             or "NAME sip:near@example.org Near Person" not in run.stdout
                             or "STATUS sip:near@example.org" not in run.stdout
                             or "NAME sip:far@example.org Far Person" not in run.stdout
                             or "STATUS sip:far@example.org" not in run.stdout
                             or "CLIENT sip:near@example.org Skype" not in run.stdout
                             or "CLIENT sip:far@example.org" in run.stdout
                             or "DISABLED sip:gone@example.org" not in run.stdout
                             or "STATUS sip:idle@example.org" not in run.stdout
                             or output.count("POLL near") != 1 or output.count("POLL far") != 1
                             or "MESSAGE acknowledged" not in output))):
        sys.exit(f"Unexpected SIP exchange ({run.returncode})\n{output}{run.stdout}{run.stderr}")
