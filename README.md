# BizLink

[Русский](README.ru.md) · **English** · [中文](README.zh-CN.md)

An unofficial client for **Skype for Business Server** (on-premises) on
Windows, Ubuntu and macOS. The interface is built with Qt 6 and QML,
signalling is based on [SIPE](https://sipe.sourceforge.net/) 1.25.0.
Licensed under GPLv2+ (see `LICENSE`).

## Features

- One-to-one and group chats, history, drafts, pasted pictures, file transfer
- Bold, italic, underline and strikethrough from a menu over the selected text
  (sent as `*bold*`, `_italic_`, `__underline__`, `~strikethrough~`)
- Delivered and read marks: real read receipts between BizLink users; with the
  official client a message counts as read once the person answers or types
- A folder of your choice for received files
- Contacts, groups, address book search, contact cards
- Presence: your own status and note, contact statuses including "On the phone"
  and "In a conference"
- Audio and video calls, screen sharing (VbSS), joining meetings by link
- Exchange (EWS) meetings for the coming week, with reminders
- Notifications, unread count on the Dock icon and a mark on it while the
  connection is lost (macOS); a grey tray icon on Windows and Ubuntu
- Your own sounds for new messages and incoming calls
- The close button quits or keeps BizLink running, minimized
- Light and dark appearance, colour themes and wallpapers behind the whole
  window, with see-through panels over them
- Checking for and installing updates from GitHub releases
- Interface in English, Russian and Chinese: the system language by default,
  changed in Settings → Language

## Installation

Ready-made builds are in [Releases](../../releases/latest).

| System | File | How to install |
|---|---|---|
| macOS 14+ (Apple Silicon) | `BizLink-<version>-macos-arm64.zip` | Unzip and move `BizLink.app` to Applications. The build is not notarized: the first time, open it with right-click → Open. |
| Windows 10/11 x64 | `BizLink-<version>-windows-x64.zip` | Unzip the `BizLink` folder anywhere and run `BizLink.exe`. Nothing to install. |
| Ubuntu 24.04 x64 | `bizlink_<version>_amd64.deb` | `sudo apt install ./bizlink_<version>_amd64.deb`. Qt, GStreamer and the TLS module come from the Ubuntu repositories. |

Windows may show a SmartScreen warning because the build is not signed:
click "More info" → "Run anyway".

To try the demo mode without a server, start the client with `--demo`
or press Ctrl+D (⌘D on a Mac) on the sign-in screen.

### Updates

The client checks the [latest release](../../releases/latest) 15 seconds
after start and then every 12 hours. The automatic check can be turned off
in Settings → Updates; to check by hand, use Help → Check for updates…
A strip at the bottom of the left pane tells you about a new version.

The Install… button asks "Install version X and restart?". After you agree,
the client downloads the file for its system, checks its SHA-256 against the
checksum GitHub publishes, replaces the application and restarts. On macOS it
replaces `BizLink.app`, on Windows the `BizLink` folder, and on Ubuntu it
installs the package with `pkexec apt-get` (the system asks for your password).
Without write access to the application folder, it offers to download the
file instead. Version 0.6.5 and earlier cannot update themselves.

## Desktop client

### Building

You need CMake, Ninja, Python 3, the portable core dependencies from the next
section, and Qt 6.4+ with Quick, Controls, Layouts, Shapes, Widgets, Network
and Test. The CI scripts for the three platforms are in
[portable.yml](.github/workflows/portable.yml).

**macOS 14+ on Apple Silicon**. Install Xcode, `pkgconf` and Qt 6.8.3.
Point `QT_ROOT_DIR` at the SDK if it is not in `.build/qt`.

```sh
scripts/build-deps.sh   # once: builds the libraries into deps/prefix
scripts/make-app.sh     # .build/desktop/gui/BizLink.app
scripts/make-release.sh # dist/BizLink-<version>-macos-arm64.zip
```

The [release build](.github/workflows/build.yml) makes packages for the three
systems: a macOS archive with Qt and the libraries (`scripts/make-release.sh`),
a portable Windows folder with every DLL and the Qt and GStreamer plugins
(`scripts/bundle-windows.py`) and a `.deb` package for Ubuntu
(`scripts/make-deb.sh`). A `vX.Y.Z` tag that matches the version in
[`gui/apple/Info.plist`](gui/apple/Info.plist) publishes all three files to
[Releases](../../releases). Running the workflow by hand builds them as
artifacts without publishing. The macOS archive is signed ad hoc by default
and is not notarized. The application ID is `ru.sfbmac.BizLink`.

`BizLink.exe` is signed when the repository has the `BIZLINK_WIN_SIGN_PFX`
(an Authenticode certificate in `.pfx` form, base64) and
`BIZLINK_WIN_SIGN_PASSWORD` secrets; without them it is unsigned. For a local
build, `scripts/sign-windows.sh` signs with the same variables (path to the
`.pfx` in `BIZLINK_WIN_SIGN_PFX`) and needs `osslsigncode`. A certificate from
the company's own CA, trusted on its PCs by group policy, removes "unknown
publisher" there; SmartScreen and Smart App Control trust only public CAs.

On macOS the client uses Network.framework and native modules for calls, files,
video and Exchange by default. `-DBIZLINK_APPLE_MEDIA=OFF` switches to the
basic build with GIO TLS; for it and for the CLI, see the TLS setup below.

**Ubuntu 24.04**. In addition to the core dependencies, install

```sh
sudo apt install clang g++ libblocksruntime-dev libnice-dev libsrtp2-dev libsecret-1-dev \
  libportal-dev libgstreamer-plugins-base1.0-dev gstreamer1.0-pipewire gstreamer1.0-libav \
  gstreamer1.0-plugins-base gstreamer1.0-plugins-good gstreamer1.0-plugins-bad gstreamer1.0-plugins-ugly \
  qt6-base-dev qt6-declarative-dev qt6-svg-dev libgl-dev fonts-dejavu-core \
  qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-layouts \
  qml6-module-qtquick-shapes qml6-module-qtquick-templates qml6-module-qtquick-window \
  qml6-module-qtqml-workerscript
cmake -G Ninja -S . -B .build/desktop -DBIZLINK_GUI=ON -DCMAKE_C_COMPILER=clang \
  -DBIZLINK_GSTREAMER=ON -DBIZLINK_TEST_CODECS=ON
```

Screen sharing on Wayland needs a working ScreenCast portal and PipeWire;
on X11 ximagesrc is used. Idle detection on Linux uses GNOME Mutter. Saving
passwords needs a Secret Service.

**Windows x64**. In MSYS2 CLANG64, install the packages from the Windows job
in CI. Audio, video and screen sharing also need the GStreamer good, bad, ugly
and libav plugins with x264enc, avdec_h264 and d3d11screencapturesrc.

```sh
export OPENSSL_MODULES="$(cygpath -m /clang64/lib/ossl-modules)"
cmake -G Ninja -S . -B .build/desktop -DBIZLINK_GUI=ON -DCMAKE_C_COMPILER=clang -DBIZLINK_GSTREAMER=ON
```

On Windows and Ubuntu, without `BIZLINK_GSTREAMER` the client is built without
calls, screen sharing and files. Finish the build on your platform with

```sh
cmake --build .build/desktop
ctest --test-dir .build/desktop --output-on-failure
```

| System | Run without connecting to a server |
|---|---|
| macOS | `open -n .build/desktop/gui/BizLink.app --args --demo` |
| Ubuntu | `.build/desktop/gui/BizLink --demo` |
| Windows (CLANG64) | `.build/desktop/gui/BizLink.exe --demo` |

### Using the client

- In demo mode, contacts, replies, calls and meetings are simulated locally.
  On the sign-in screen, open it from the right-click menu on the logo or with
  Ctrl+D (⌘D on a Mac). To connect, start the client without `--demo` and
  enter your SIP address and password. Under "Advanced" you can set the domain
  login, the server, the TLS port and the authentication method. An empty
  server field turns on auto-discovery.
- When "remember password" is on, Qt keeps its own entry in Keychain,
  Windows Credential Manager or Secret Service. Signing out explicitly turns
  off automatic sign-in.
- Click a contact to see the card, double-click to chat. Ctrl+F or ⌘F searches
  the list, Ctrl+Shift+F or ⌘⇧F searches messages; search is also in the
  right-click menu on a contact's name. Click your status to change it.
  The Theme and Sign out buttons are at the bottom of the left pane; Theme
  switches light and dark, and its right-click menu has "Like the system".
  Appearance and sign-out are also available by clicking your own name.
  Enter sends a message, Shift+Enter adds a line. Hover over the send time to
  see the SIP confirmation; a message that timed out gets a "?" mark and is
  not resent automatically. The Help menu has About BizLink with the version,
  the protocol log, the update check and the list of all versions.
- A contact in a call shows as "On the phone", in a conference as "In a
  conference". While you share your screen, the client publishes the
  presenting status at the Do not disturb level; your previous status comes
  back when sharing ends.
- While connected, the client notifies you about messages outside the visible
  active chat, received files, and meetings five minutes before they start.
  Clicking a notification opens the chat or meeting. On macOS, allow BizLink
  notifications at the first sign-in. On Windows, the tray icon leads to the
  last notification.
- In a one-to-one chat, paste a picture with ⌘V or Ctrl+V and confirm sending.
  The PNG is kept in the `Sent` folder of the application data; other sent files
  open from where they are. Clicking a thumbnail enlarges the picture, clicking
  the name opens the document or, for other file types, its folder. The context
  menu offers the folder and copying the path.
- Files are always accepted automatically. Files from contacts from 1 byte to
  100 MiB inclusive are saved to `BizLink` in the Downloads folder; otherwise
  the client asks first. Received files are never opened automatically.
- The Meetings tab shows the next seven days. The client also matches the names
  of audio conferences in the call log and chats against the calendar for the
  previous seven days. The EWS address must use HTTPS and match the SIP domain
  or a subdomain of it. Links in invitation text depend on the platform.
- The last 200 messages of each one-to-one conversation and 500 calls are kept
  in unencrypted local JSON, per profile, in `AppDataLocation/History`. Drafts
  and group chats are kept in memory. The diagnostic log may contain the names
  and addresses of the people you talk to.
- On macOS and Windows the client always writes a protocol log for bug reports,
  with passwords and tokens removed: `~/Library/Logs/BizLink/sipe.log` and
  `%LOCALAPPDATA%\BizLink\Logs\sipe.log`. The previous launch is kept as
  `sipe.prev.log`.

The tests also check that a plain SIP reply instead of TLS is refused, the
handling of sample Exchange XML, and interface scenarios. The
`BIZLINK_TEST_CODECS` option adds a check with synthetic audio and video.
Real devices, corporate Exchange, traversal through Edge and compatibility with
other people's clients need checking on the target systems.

## Portable core and console clients

CMake builds the `bizlink_core` library, the interactive client `sfb-cli` and
the diagnostic tool `sfb-smoke`, without Swift or Apple frameworks.

### Dependencies

- Ubuntu 24.04 — `sudo apt install build-essential cmake ninja-build pkg-config libglib2.0-dev libssl-dev libxml2-dev glib-networking python3`.
- macOS — you need CMake, Ninja, Python 3 and pkgconf. After
  `scripts/build-deps.sh`, run `source scripts/env.sh` before building with
  CMake. For TLS, run `scripts/build-portable-tls.sh` once, then in every new
  terminal run `source scripts/portable-env.sh` from the project root. It loads
  the GIO OpenSSL module from `.build` and the root certificates from
  `/etc/ssl/cert.pem`. Use `SSL_CERT_FILE` for your own set of trusted roots
  in PEM.
- Windows — use the MSYS2 CLANG64 terminal. The packages and the
  `OPENSSL_MODULES` setting are in [portable.yml](.github/workflows/portable.yml).

### Building and tests

```sh
cmake -G Ninja -S . -B .build/portable
cmake --build .build/portable
ctest --test-dir .build/portable --output-on-failure
```

The tests start a local SIP server on a free port. After a 401 the server
checks for the NTLM header in the repeated REGISTER and answers 200 or 403.
Another test sends the client a local MESSAGE and checks the text and the
200 OK. Passwords and TLS are not checked by the local tests. The `tcp` mode is
allowed only for 127.0.0.1 and always uses the test password.

### Interactive client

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

### Checking the connection with sfb-smoke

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
Exit codes: 0 registered, 1 initialization error, 2 wrong arguments,
3 connection or registration error, 4 more than 20 seconds.

In the portable build, use one client on the main GLib thread. Call the API
outside event handlers and keep the default `GMainContext` running. Calls,
screen sharing and files are not available there yet.

## Layout

```
vendor/sipe/            SIPE 1.25.0 core, unchanged except as listed in vendor/README.vendor
Sources/CSipe/
  include/csipe.h       C API (events and commands)
  config/config.h       replaces the autotools config.h
  backend/              sipe-backend.h implementation for macOS:
    sfb-client.c          lifecycle, events, status, IM, chats, search, markup
    sfb-net.c             TCP/TLS over Network.framework, DNS SRV via dnssd, GCD timers
    sfb-buddy.c           contact list, contact details, MIME multipart
    sfb-media.c           calls, video, ICE (libnice), SRTP (libsrtp2)
    sfb-audio.c           audio (VoiceProcessingIO), G.722 / G.711
    sfb-ft.c              file transfer
    sfb-appshare.c        screen sharing
Sources/SfbKit/         macOS adapters for video, calendar and Keychain
gui/                    Qt/QML interface and platform adapters
portable/               portable SIPE backend and console clients
```

The native macOS backend runs SIPE on a serial GCD queue. The portable backend
uses the GLib main loop.

TLS is checked against the system trust store. If the server certificate comes
from an internal CA, install the organization's root certificate in Keychain
Access and mark it as trusted.

## Known limitations

- No Kerberos/SSO.
- The RDP line of screen sharing does not connect through Edge (libnice does not
  relay ICE-TCP); the screen goes as a video stream.
- The macOS archive is for Apple Silicon, the Ubuntu package for x86_64.
- The macOS and Windows builds are not notarized or signed with a developer
  certificate unless the signing secrets are set (see Building).
