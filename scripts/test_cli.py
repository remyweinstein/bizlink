"""Interactive client tests. No real credentials or external server."""
from pathlib import Path
import subprocess
import sys

client, scenario = sys.argv[1:]
if scenario == "demo":
    result = subprocess.run(
        [client, "--demo"], check=True, capture_output=True, encoding="utf-8",
        input="/help\n/contacts АННА\n/status ivan@example.org\n/chats\n"
              "/chat SIP:ANNA@example.org\nПривет мир\n/history\n/back\n"
              "/send lena@example.org Демо\n/history lena@example.org\n"
              "/chat nobody@example.org\n/quit\n", timeout=5)
    assert "Всего найдено — 1" in result.stdout and "busy" in result.stdout, result.stdout
    assert result.stdout.count("Эхо · Привет мир") == 2, result.stdout
    assert result.stdout.count("Эхо · Демо") == 2, result.stdout
    assert "Контакт не найден" in result.stdout, result.stdout
    # EOF exits; a fresh process must not retain the last conversation.
    result = subprocess.run([client, "--demo"], input="/history lena@example.org\n",
                            encoding="utf-8", capture_output=True, check=True, timeout=5)
    assert "История текущего сеанса пуста" in result.stdout, result.stdout
    sys.exit(0)

server = Path(__file__).with_name("fake_sip_server.py")
outbound = scenario == "outbound"
options = ["--send-once", "sender@example.org"] if outbound else []
with subprocess.Popen([sys.executable, str(server), "0", "--accept", "--message", "--" + scenario],
                      stdout=subprocess.PIPE, encoding="utf-8") as registrar:
    try:
        port = registrar.stdout.readline().split()[1]
        with subprocess.Popen([client, *options, "test@example.org", "127.0.0.1", port, "tcp"],
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              encoding="utf-8") as cli:
            try:
                # The GLib loop must receive the IM while stdin remains idle.
                for line in cli.stdout:
                    if "Local message" in line:
                        break
                else:
                    sys.exit("No inbound IM")
                output, _ = cli.communicate(
                    "/send sender@example.org Привет BizLink\n/send sender@example.org duplicate\n/quit\n"
                    if outbound else "/chats\n/chat sender@example.org\nprivate-draft-one\n/draft\n"
                    "/send sender@example.org private-draft-two\n/history\n"
                    "/discard\n/draft\n/quit\n", timeout=6)
            finally:
                if cli.poll() is None:
                    cli.kill()
        wire, _ = registrar.communicate(timeout=4)
    finally:
        if registrar.poll() is None:
            registrar.kill()
    assert not cli.returncode and not registrar.returncode, (output, wire)
    if outbound:
        assert "Single INVITE accepted" in wire, wire
        assert "SIP 200 (INVITE)" in output and "уже использована" in output, output
        sys.exit(0)
    assert "MESSAGE acknowledged" in wire and "No outgoing IM" in wire, wire
    assert "Stale INFO answered" in wire, wire
    assert "Local message" in output and "Нет черновика" in output, output
    assert "private-draft-one" in output and "private-draft-two" in output, output
