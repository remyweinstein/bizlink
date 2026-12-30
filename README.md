# BizLink: Skype for Business client for Linux, macOS and Windows

[Русский](README.ru.md) · **English** · [中文](README.zh-CN.md)

**BizLink is an open-source desktop client for Skype for Business Server
(on-premises).** It is for people whose company still runs its own Skype for
Business server and who need chat, calls, screen sharing and meetings on Linux,
a Mac or Windows. Microsoft has no Linux client, and its Mac client
[needs an Edge Server and a reverse proxy](https://learn.microsoft.com/en-us/skypeforbusiness/plan-your-deployment/clients-and-devices/mac-requirements); BizLink signs in
to the server directly over SIP/TLS.

Use it as an alternative to the official Skype for Business client or to Pidgin
with the SIPE plugin. It does **not** work with Microsoft Teams, consumer Skype
or the retired Skype for Business Online. BizLink is unofficial and is not
affiliated with Microsoft.

**[Download the latest release](../../releases/latest)** ·
[Installation](#installation) · [Comparison](#comparison) · [FAQ](#faq)

![BizLink chat window with the contact list, presence statuses and call buttons](docs/images/chats-en.png)

## Features

- One-to-one and group chats, history, drafts, pasted pictures, file transfer
- Bold, italic, underline and strikethrough from a menu over the selected text
  (sent as `*bold*`, `_italic_`, `__underline__`, `~strikethrough~`)
- Delivered and read marks: real read receipts between BizLink users; with the
  official client a message counts as read once the person answers or types
- Reactions to messages: on the message itself between BizLink users, others
  get a message with a quote and the emoji
- Editing and deleting sent messages within an hour, between BizLink users; others
  get the correction as a new message
- Voice input: speech becomes text on your computer, without a cloud service
- A folder of your choice for received files
- Contacts, groups, address book search, contact cards with the manager and the
  employees (from Exchange)
- Presence: your own status and note, contact statuses including "On the phone"
  and "In a conference"
- Audio and video calls, screen sharing (VbSS), joining meetings by link
- Call and conference recording, and recordings turned into text with the time and
  who spoke, on your computer, without a cloud service
- A single window shared from Skype for Business (RDP), in a direct call or a meeting;
  you can also control it, if the other person agrees
- Your screen can be shown over RDP too: to those whose program does not take
  video, or by your choice. The other person can then control it if you allow it,
  and you can stop that at any time
- Exchange (EWS) meetings for the next 30 days, with reminders; answering invitations; scheduling a meeting with a Skype link, repetition and formatted text, with a look at when the people are free
- Notifications, unread count on the Dock icon and a mark on it while the
  connection is lost (macOS); on Windows and Linux, the unread
  count on the tray and taskbar icons, and a grey tray icon without a connection
- Your own sounds for new messages and incoming calls
- The close button keeps BizLink running, minimized (in the tray on Windows and Linux), or quits it if set so
- Light and dark appearance, colour themes and wallpapers behind the whole
  window, with see-through panels over them
- Checking for and installing updates from GitHub releases
- Interface in English, German, Spanish, French, Portuguese (Brazil), Russian
  and Chinese: the system language by default,
  changed in Settings → Language

## Installation

Ready-made builds are in [Releases](../../releases/latest).

| System | File | How to install |
|---|---|---|
| macOS 14+ (Apple Silicon) | `BizLink-<version>-macos-arm64.zip` | Unzip and move `BizLink.app` to Applications. The build is not notarized: the first time, open it with right-click → Open. |
| Windows 10/11 x64 | `BizLink-<version>-windows-x64.zip` | Unzip the `BizLink` folder anywhere and run `BizLink.exe`. Nothing to install. |
| Ubuntu 24.04 x64 | `bizlink_<version>_amd64.deb` | `sudo apt install ./bizlink_<version>_amd64.deb`. Qt, GStreamer and the TLS module come from the Ubuntu repositories. |
| Ubuntu 26.04 x64 | `bizlink_<version>_amd64-ubuntu26.04.deb` | The same, with this file. |
| Debian 13 x64 | `bizlink_<version>_amd64-debian13.deb` | The same, with this file. |
| Linux x64, without installation | `BizLink-<version>-x86_64.AppImage` | One file with Qt and the codecs in it; nothing is added to the system. See below. |

The AppImage needs glibc 2.35 or newer: Ubuntu 22.04, Debian 12, Fedora 36 and later.
Put the file where it will stay, for example in `~/Applications`, allow it to run
(Properties → Executable as Program, or `chmod +x BizLink-*.AppImage`) and open it. No
password is needed, for updates either. If it says that FUSE is missing, start it with
`--appimage-extract-and-run`. To remove BizLink, delete the file.

Windows may show a SmartScreen warning because the build is not signed:
click "More info" → "Run anyway". See the
[Code signing policy](docs/code-signing.md).

To try the demo mode without a server, start the client with `--demo`
or press Ctrl+D (⌘D on a Mac) on the sign-in screen.

BizLink checks for new versions and installs them after you agree; see
[Updates](docs/usage.md#updates).

## Comparison

Checked in December 2026.

| | BizLink | Microsoft Skype for Business client | Pidgin + SIPE plugin |
|---|---|---|---|
| Linux | Ubuntu 24.04 and 26.04, Debian 13; AppImage for others, x64 | No | Yes |
| macOS | 14+, Apple Silicon | [Yes](https://learn.microsoft.com/en-us/skypeforbusiness/plan-your-deployment/clients-and-devices/mac-requirements), needs an Edge Server and a reverse proxy | Not in Pidgin; SIPE has a plugin for Adium |
| Windows | 10/11 x64, no installation | [Yes](https://learn.microsoft.com/en-us/skypeforbusiness/plan-your-deployment/clients-and-devices/windows-requirements) | Yes |
| One-to-one and group chat | Yes | Yes | Yes |
| Audio and video calls | Yes | Yes | Yes, if the plugin is built with them |
| Screen sharing | Yes | Yes | Yes, if the plugin is built with it |
| Exchange calendar | Meetings for the next 30 days, scheduling, reminders | Yes | For your presence status |
| Kerberos / single sign-on | Kerberos, with the ticket of the system | Yes | Yes, depends on the system |
| Licence | GPLv2+, open source | Proprietary | GPLv2+, open source |
| Support | New versions in [Releases](../../releases) | 2016 and 2019 clients [ended on 14 October 2025](https://techcommunity.microsoft.com/blog/skype_for_business_blog/support-for-skype-for-business-server-2015-and-skype-for-business-server-2019-en/4460729); the [Mac client](https://www.microsoft.com/en-us/download/details.aspx?id=54108) was updated in August 2026 | Latest version, [1.25.0](https://sipe.sourceforge.io/), is from October 2019 |

Choose the official client if you need vendor support.
Choose Pidgin if you want several chat networks in one window.

## FAQ

### Is there a Skype for Business client for Linux?

Microsoft does not make one. BizLink has `.deb` packages for Ubuntu 24.04,
Ubuntu 26.04 and Debian 13 (x64), with chat, audio and video calls, screen sharing and Exchange meetings.
For other distributions with glibc 2.35 or newer there is an AppImage, one file that
runs without installation; we have started it on Fedora 43.

### Does BizLink work with Microsoft Teams or Skype for Business Online?

No. It connects only to Skype for Business Server that a company runs itself.
Microsoft closed Skype for Business Online in 2021, and Teams uses different
protocols.

### How is BizLink different from Pidgin with SIPE?

BizLink uses the same SIPE 1.25.0 core for signalling, with its own changes, and
adds its own interface, calls, video-based screen sharing, a list of Exchange
meetings and ready-made builds for three systems. Pidgin supports other chat
networks; BizLink does not.

### Does BizLink run on Intel Macs?

Prebuilt binaries are provided for Apple Silicon. Intel Mac users can build
BizLink from source following the [Building guide](docs/building.md); macOS 14 or
newer is needed. Such a build tells about new versions, but does not install them.

### Can I sign in with Kerberos or single sign-on?

With Kerberos, yes: choose it under "Advanced" → "Authentication", and BizLink signs
in with the domain account of the computer, without a password. The computer needs a
Kerberos ticket and access to a domain controller, so outside the office a VPN is
usually needed. This was checked with a test Kerberos server, not yet with a real
Skype for Business Server. Sign-in through a browser (ADFS, Entra ID, MFA)
is the "Browser" method in the same place, new and [not yet checked with a real server](docs/usage.md). Otherwise BizLink uses a SIP address, a password and, if needed, a domain
login (`DOMAIN\user`), with NTLM or TLS-DSK.

### Where are my password and messages stored?

A remembered password is kept in Keychain, Windows Credential Manager or Secret
Service on Linux. The last 200 messages of each chat and 500 calls are
kept on your computer in JSON files that are **not encrypted**. Calls you record, and their
text, stay on your computer too, not encrypted. More in
[Using BizLink](docs/usage.md) and [Security](docs/SECURITY.md).

### Can I try BizLink without a server?

Yes. Start it with `--demo`, or press Ctrl+D (⌘D on a Mac) on the sign-in screen.
Contacts, replies, calls and meetings are simulated on your computer.

## Known limitations

- With the sign-in through a browser (ADFS, Entra ID, MFA) there is no Exchange calendar; on Windows and Linux
  it needs an application ID from the administrator.
- A screen that comes as video cannot be controlled. BizLink itself shares the whole screen, not a single window:
  as video (VbSS), and nobody can control it then, or over RDP, if you choose
  so or the other person's program declines the video.
- To let others control your screen, macOS wants BizLink to be allowed in
  Privacy & Security → Accessibility. On Windows, windows of programs run as
  administrator do not obey them. On Linux with Wayland, tick the control before sharing:
  the system then asks whether to allow the mouse and the keyboard.
- While you control a screen, letters depend on the keyboard layout chosen on the
  other computer, and on yours while others control it. Between a Mac and a PC,
  ⌘ works as the left Ctrl and the other way round.
- RDP may not connect through Edge (libnice does not relay ICE-TCP).
- Looking at a screen in a meeting makes the server show it to everybody over
  RDP instead of video, as with any viewer without video sharing.
- The macOS archive is for Apple Silicon (on Intel, [build from source](docs/building.md)), the Linux packages for x86_64.
- The macOS and Windows builds are not notarized or signed with a developer
  certificate unless the signing secrets are set (see
  [Building](docs/building.md)).
- If the server certificate comes from an internal CA, the organization's root
  certificate must be trusted by the system (see
  [Certificates](docs/usage.md#certificates)).

## Documentation

- [Using BizLink](docs/usage.md): sign-in, chats, files, meetings, logs, updates
- [Building](docs/building.md): macOS, Ubuntu and Windows, tests, source layout
- [Console clients](docs/cli.md): `sfb-cli` and the `sfb-smoke` connection check
- [Security](docs/SECURITY.md): connections, password, data on the computer, reporting a vulnerability
- [Code signing policy](docs/code-signing.md) and privacy

## Licence

GPLv2+, see [LICENSE](LICENSE). The interface is built with Qt 6 and QML;
signalling is based on [SIPE](https://sipe.sourceforge.net/) 1.25.0. Screens
shared over RDP are shown with [FreeRDP](https://www.freerdp.com/) (Apache-2.0).
Speech is recognized with [whisper.cpp](https://github.com/ggml-org/whisper.cpp) (MIT).
