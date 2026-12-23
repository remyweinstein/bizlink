# Console clients: sfb-cli and sfb-smoke

[Русский](cli.ru.md) · **English** · [中文](cli.zh-CN.md) · [README](../README.md)

Terminal tools for Skype for Business Server. To build them and set up TLS, see [Building BizLink](building.md).

## Interactive client

After building on macOS or Ubuntu, try `scripts/bizlink --demo`. On Windows,
run `.build/portable/sfb-cli.exe --demo` from the MSYS2 UCRT64 terminal.
Demo mode works without a network or an account. A sample session:

```text
/contacts
/chat anna@example.org
Hello!
/history
/back
/quit
```

To connect to a real server on macOS or Ubuntu, use the command below with
your own addresses and login. `SFB_LOGIN` can be left out if the login is the
same as the SIP address.

```bash
SFB_LOGIN='DOMAIN\user' scripts/bizlink user@example.org sip.example.org 5061
```

The script asks for the password without echoing it and passes it to the client
in the `SFB_PASSWORD` environment variable. To run the client directly on any
platform, set that variable in the current session and run
`.build/portable/sfb-cli user@example.org sip.example.org 5061 tls`.
Signing in needs a configured GIO TLS module. The client connects to the given
server and loads the contacts asynchronously.

**Outgoing messages and the typing indicator are off by default.** Text in an
open chat and the `/send` command replace the contact's local draft; in demo
mode a simulated reply appears instead. The history keeps up to 200 messages per
person for the current session. On exit, the history and drafts are cleared from
memory; text may remain in the terminal scrollback.

To send a single message, start the client with `--send-once` and the exact
contact address. When running directly, set up `SFB_PASSWORD`, `SFB_LOGIN` and
TLS first, as described above.

```bash
.build/portable/sfb-cli --send-once colleague@example.org user@example.org sip.example.org 5061 tls
```

After the contacts load, check the address with `/status colleague@example.org`.
Only an explicit `/send colleague@example.org text` sends the message. The
address must be in your contacts or incoming conversations; ordinary text stays
a draft. The client allows one attempt per session, even if it fails. A SIP 200
reply confirms that the message was accepted at the protocol level, not that it
was read. Without a confirmation, the client does not resend the text.

| Command | Action |
|---|---|
| `/contacts [text]` | Show the list or find a contact by part of a name or address |
| `/status [address]` | Show your status or a contact's status |
| `/chats` | Show conversations, unread messages and drafts |
| `/chat address` | Open a chat from the contacts or incoming conversations |
| `/history [address]` | Read the history of the open chat or of an address |
| `/send address text` | A draft, a local echo in demo mode, or the one send with `--send-once` |
| `/draft`, `/discard` | Show or delete the draft of the open chat |
| `/back` | Leave the chat |
| `/help`, `/quit` | Show help or end the session |

## Checking the connection with sfb-smoke

TLS needs a GIO TLS implementation (such as glib-networking) and a trusted
server certificate; NTLM needs the OpenSSL 3 legacy provider. In a separate
Bash session you can enter the password without saving it in the history:

```bash
read -rsp 'SfB password> ' SFB_PASSWORD
echo
printf '%s\n' "$SFB_PASSWORD" | .build/portable/sfb-smoke --password-stdin \
    --watch 25 --summary user@example.org sip.example.org 5061 tls
unset SFB_PASSWORD
```

Without `--watch`, the client exits after registering. With `--watch N` it
listens to events for N seconds, then unregisters. `--summary` hides names and
the text of incoming messages. In the final line, `contacts` is the number of
unique SIP addresses, `with_status` how many of them got a status, and
`incoming` the number of one-to-one messages. Without `--summary`, the terminal
shows contacts, statuses and the content of incoming messages.

If the login differs from the SIP address, set `SFB_LOGIN` to `DOMAIN\user`.
With `--kerberos`, `sfb-smoke` and `sfb-cli` use the Kerberos ticket of the system
instead of a password.
Exit codes: 0 registered, 1 initialization error, 2 wrong arguments,
3 connection or registration error, 4 more than 20 seconds.

In the portable build, use one client on the main GLib thread. Call the API
outside event handlers and keep the default `GMainContext` running. Calls,
screen sharing and files are not available there yet.
