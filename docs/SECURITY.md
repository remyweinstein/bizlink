# Security

[Русский](SECURITY.ru.md) · **English** · [中文](SECURITY.zh-CN.md)

For administrators who decide whether BizLink may be used with a work account:
where it connects, what happens to the password and what stays on the computer.
Checked against the source code of version 0.10.4.

## In short

- No telemetry, advertising or analytics. The project has no servers of its own.
- SIP sign-in starts over TLS only. A certificate the system does not trust is
  refused, and there is no "connect anyway" button. Your server, once reached over TLS,
  can redirect the client to a connection without encryption (TCP), and BizLink follows.
- The password is saved only if you ask for it, in the credential store of the system.
- The message history on the computer is **not encrypted**.
- Sign-in through a browser, with MFA, is new and has not been checked with a real server.
- BizLink has not had an independent security audit. The [source](https://github.com/remyweinstein/bizlink)
  is open under GPLv2+.

## Where it connects

| Where | How | What for |
|---|---|---|
| Skype for Business Server | SIP over TLS, port 5061 unless another is set | Sign-in, status, messages, call set-up |
| Web services of Skype for Business and Exchange | HTTPS; HTTP is also tried while looking for them, without the password | Finding the server, address book, calendar |
| The other person or your organization's Edge Server | UDP and TCP, ports chosen for each call | Calls, screen sharing, files |
| `login.microsoftonline.com` and your ADFS | HTTPS, only if the web services ask for federated sign-in, or with the "Browser" method | Sign-in: with the user name and password, or on their own page |
| `api.github.com`, `github.com` | HTTPS | Checking for updates, and downloading one after you agree; the speech model for voice input, also after you agree |

The update check can be turned off with "Check for updates automatically" in
Settings or with the environment variable `BIZLINK_NO_UPDATE_CHECK`.

## Password and sign-in

- "Remember the password and sign in automatically" keeps the password in Keychain (macOS),
  Credential Manager (Windows) or Secret Service (Linux). Turning it off deletes
  the saved password. Without it the password stays in memory while the program runs.
- NTLM (version 2), TLS-DSK and Kerberos are supported. Kerberos uses the ticket of the
  system and needs no password; it has been checked with a test server only.
- The TLS-DSK handshake inside SIP uses TLS 1.2 (AES, SHA-256), or 1.1 and 1.0 with a server that has nothing newer.
  A server that allows only ECDHE or only TLS 1.3 there is not supported.
- The web services get the password, or an NTLM response made from it, over HTTPS only. An
  address from a meeting link, a contact's card or an answer that came over HTTP gets it only
  within the domain of your sign-in or mail address, or at the Exchange server already found.
  Versions up to 0.10.3 did not check this: **update them**.
- The "Browser" method (OAuth 2.0 with PKCE) opens the page of ADFS or Entra ID that your server names, over HTTPS
  only. BizLink does not store what you type there. On macOS the page is in a window of BizLink, with its host in the title and no
  cookies kept; with an application ID of your organization it is in your browser, and the answer comes to
  `localhost:47815`. The access token goes only to the web services it is for. With "Sign in automatically" the refresh
  token is kept where the password would be. Tokens are not written to the log.
- Without an application ID of its own BizLink uses the one of Microsoft Office, so in the ADFS or Entra ID log it
  looks like Office. An administrator who wants to tell them apart, or to allow BizLink alone, registers it separately.
- "Introduce itself as: Official client" sends the User-Agent of Skype for Business 2016. It is off by default. It can get
  past a client version policy, so ask the administrator first: better let `BizLink` in by that policy.
- Do not weaken your policy for BizLink: if it does not let BizLink in, use the official client.

## Messages, calls and files

- Messages are protected by TLS on the way to the server. This is not end-to-end
  encryption: the server sees them, as with the official client.
- Calls and screen sharing use SRTP (AES-128). Whether encryption is required, optional
  or off is decided by the policy of your server.
- Files up to 100 MB from people in your contact list are **received without asking** into
  the folder for received files. Others wait for your consent. BizLink opens only documents,
  pictures, sound and video; for anything else it shows the folder.
- Another person can control your screen only while you share it over RDP and after you
  press "Allow". You can take the control back at any time. The clipboard and disks are not shared.
- A call is recorded only after you press the record button. The recording is not sent
  anywhere, and it is turned into text on the computer, when you ask for it. BizLink writes in the chat of the call when it begins and when you stop it.
  **Those who came by phone, joined later or do not look at the chat will not see it**: telling them is up to you.
- Voice input is recognized on the computer. The recording stays in memory until it is
  recognized, is not written to disk and is not sent anywhere.
- Links open in your browser, and only when you click them.

## What stays on the computer

| What | Where | Protection |
|---|---|---|
| Last 200 messages of each chat, 500 calls | `History` in the data folder | Not encrypted; the file is readable by its owner only (macOS, Linux) |
| Pictures you pasted into chats | `Sent` in the data folder | Not encrypted, not deleted automatically |
| Received files | The folder you chose, or Downloads | Ordinary files |
| Calls you recorded, and their text | `Recordings` in the data folder | Not encrypted, not deleted automatically; readable by their owner only (macOS, Linux) |
| Speech model, if you downloaded it | `Speech` in the data folder | An ordinary file without your data |
| Photos of contacts | The cache folder of the system | Not encrypted |
| Protocol log, on by default on macOS and Windows | `~/Library/Logs/BizLink`, `%LOCALAPPDATA%\BizLink\Logs` | Not encrypted; the password and the NTLM session key are not written |

The data folder is `~/Library/Application Support/BizLink/BizLink` on macOS,
`%APPDATA%\BizLink\BizLink` on Windows and `~/.local/share/BizLink/BizLink` on Linux.

Use disk encryption (FileVault, BitLocker, LUKS) on computers with BizLink.

**The log is confidential.** It contains names, addresses, messages and technical sign-in
data. The program never sends it anywhere. Do not attach it whole to a public issue. To turn
it off, use Settings → Protocol log.

## Builds and updates

- Releases are built by [GitHub Actions](../.github/workflows/build.yml) from a version tag.
- An update is installed only after you agree. Its SHA-256 is compared with the one GitHub
  gives. This finds a damaged download, but would not help if the project's GitHub account
  were taken over.
- The macOS build is not notarized and the Windows build is not signed yet, see the
  [code signing policy](code-signing.md).

## Before you allow it

1. Try the interface without a server: `--demo`.
2. Install the root certificate of your organization if the server uses an internal CA.
3. Test with a separate account that has no special rights.
4. Decide about the log, updates and disk encryption.

## Reporting a vulnerability

Report it [privately on GitHub](https://github.com/remyweinstein/bizlink/security/advisories/new): only the maintainers see the report.
Do not write about it in a public issue. Leave out passwords, whole logs and addresses of
your servers. Fixes go into the latest version only.
