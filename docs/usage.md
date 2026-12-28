# Using BizLink

[Русский](usage.ru.md) · **English** · [中文](usage.zh-CN.md) · [README](../README.md)

Signing in, chats, files, meetings, updates, and where BizLink keeps its data.

- In demo mode, contacts, replies, calls and meetings are simulated locally.
  On the sign-in screen, open it from the right-click menu on the logo or with
  Ctrl+D (⌘D on a Mac). To connect, start the client without `--demo` and
  enter your SIP address and password. Under "Advanced" you can set the domain
  login, the server, the TLS port and the authentication method. An empty
  server field turns on auto-discovery.
- "Kerberos" as the authentication method signs in with the domain account of the
  computer: no user name or password is asked for, and the Exchange calendar uses
  the same ticket. On macOS and Linux check the ticket with `klist` and get one
  with `kinit user@DOMAIN`. "Sign in automatically" then keeps no password.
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
  not resent automatically: it may have been delivered, and a late confirmation
  replaces the mark. The Help menu has About BizLink with the version,
  the protocol log, the update check and the list of all versions.
- A contact in a call shows as "On the phone", in a conference as "In a
  conference". While you share your screen, the client publishes the
  presenting status at the Do not disturb level; your previous status comes
  back when sharing ends.
- The card of a contact shows their manager. A click on "Organization" opens all the
  managers above, the person with an arrow under "Same manager" (a click on that
  title opens all the colleagues) and the employees. A click on a person opens their card. The data comes from Exchange;
  without it the card has no such section.
- The contacts have three views: Groups, Status (the available first, then busy, do
  not disturb, away and offline; everyone once) and Relationships, by privacy level.
- A contact's privacy level (what they see of you) is in their right-click menu:
  friends and family, workgroup, colleagues, external contacts, blocked, or
  automatic. The server keeps the levels, Skype for Business shares them. The
  Relationships view of the contacts lists people by level, the blocked ones too
  even if they are not contacts.
- A call, a conference and a screen shown to you open in place of the chat, not in
  a window of their own; the button in the call opens the chat beside it. In a
  conference everybody has a tile of the same size, with the photo or the camera,
  and whoever speaks has an orange frame. A crossed-out microphone beside the name
  means that it is off; the others see yours too. Your own camera is shown in a corner.
- The round button beside the microphone records the call, a second click ends the
  recording. If another person is added, the conference is recorded too, into a file of its
  own. The recordings are listed under "Recordings" in the call log and in the "View" menu:
  listen, open the folder, delete. A WAV file has you on the left channel and the others on
  the right, about 230 MB an hour. The others are not told of the recording: tell them.
- "Transcribe" beside a recording turns it into text on this computer, with the speech model
  and the language of the voice input. The text shows the time and who spoke: you and the
  other person, and in a conference the people by name, as far as the server told who was
  speaking. It can be copied, and it is deleted together with the recording. The program
  makes mistakes: check what matters by the sound.
- The button above the chat list folds it to a narrow panel with photos. During a
  call, a conference or screen sharing it folds by itself and unfolds afterwards,
  unless you had folded it yourself.
- While you show a screen, it has a yellow frame and a panel with pens: draw
  over the screen, undo, erase, stop presenting. Esc (on Ubuntu with Wayland,
  a right click) ends drawing, the drawing stays until you erase it. The other
  person sees the drawing. On macOS and on Windows 10 2004 or later they do
  not see the frame and the panel; on Ubuntu they do, as the system captures
  the whole screen.
- While connected, the client notifies you about messages outside the visible
  active chat, received files, and meetings five minutes before they start.
  Clicking a notification opens the chat or meeting. On macOS, allow BizLink
  notifications at the first sign-in. On Windows, the tray icon leads to the
  last notification.
- Your status is shown on the BizLink icon: in the Dock on macOS, on the taskbar and in the
  tray on Windows, in the tray on Ubuntu.
- In a one-to-one chat, paste a picture with ⌘V or Ctrl+V and confirm sending.
  The PNG is kept in the `Sent` folder of the application data; other sent files
  open from where they are. Clicking a thumbnail enlarges the picture, clicking
  the name opens the document or, for other file types, its folder. The context
  menu offers the folder and copying the path.
- The microphone button by the message field is voice input: click it, speak, and click
  again or press Enter; Esc drops the recording. The text appears at the cursor and is not
  sent by itself. A recording lasts up to five minutes. The first time, BizLink offers to
  download a speech model from GitHub: the accurate one (190 MB) or, chosen in Settings →
  Voice input, the fast one (60 MB). Speech is expected in the language of the interface;
  "I speak different languages" tells it by the speech. During a call the button is off.
- Files are always accepted automatically. Files from contacts from 1 byte to
  100 MiB inclusive are saved to `BizLink` in the Downloads folder; otherwise
  the client asks first. Received files are never opened automatically.
- The Meetings tab shows the next seven days. The client also matches the names
  of audio conferences in the call log and chats against the calendar for the
  previous seven days. The EWS address must use HTTPS and match the SIP domain
  or a subdomain of it. Links in invitation text depend on the platform.
- A meeting or a group chat you have left stays in the list. "Return to the meeting" in
  its header joins it again, and people can be added there as before. The server
  keeps such meetings for a limited time; if it is gone, BizLink says so.
- Contacts tell their status as it changes. For people outside the contact list
  (conversations, search results) BizLink asks the server when you open or find
  them and then once a minute.
- A small BizLink badge by a name in the chats, contacts and the chat header marks a person whose
  last message or call came from BizLink; an orange bubble marks SkyWork Business,
  a light blue "S" the Microsoft client. Skype for Business on a computer is
  recognised by its status or by a message or a call.
  A grey "?" means the client is not known yet. Contacts online are asked
  with a silent SIP OPTIONS request, one every 2.5 seconds and once per session,
  the unknown first; opening a contact asks at once. Whoever does not answer and has
  the status of Skype for Business on a computer is shown with it. Each of your
  computers finds this out by itself, so for a person with several clients they may differ.
- Important messages: press "!" next to the send button before sending. It applies to
  one message and only in one-to-one chats. BizLink on the other side shows
  "Important" on the message and "❗" in the notification.
- Reactions: point at a message, press the heart and choose an emoji. If the
  other person uses BizLink, both of you see it on the message itself; click it
  to take it back. A faded reaction is not confirmed yet: the person is offline
  or has a version without reactions. It is sent again when they come online
  (within seven days of the message). The official client and group chats know
  no reactions: they get an ordinary message with a quote and the emoji, while
  you see the reaction on the message. It cannot be taken back; a red outline
  means it was not delivered.
- The last 200 messages of each conversation, one-to-one or group, and 500
  calls are kept in unencrypted local JSON, per profile, in
  `AppDataLocation/History`. Drafts are kept in memory. The diagnostic log may contain the names
  and addresses of the people you talk to.
- On macOS and Windows the client writes a protocol log for bug reports,
  with passwords and tokens removed: `~/Library/Logs/BizLink/sipe.log` and
  `%LOCALAPPDATA%\BizLink\Logs\sipe.log`. The previous launch is kept as
  `sipe.prev.log`. Settings → Protocol log switches it off and
  has a button that shows the folder.

## Certificates

TLS is checked against the system trust store. If the server certificate comes
from an internal CA, install the organization's root certificate in Keychain
Access and mark it as trusted.

## Updates

The client checks the [latest release](../../../releases/latest) 15 seconds
after start and then every 12 hours. The automatic check can be turned off
in Settings → Updates; to check by hand, use Help → Check for updates…
A strip at the bottom of the left pane tells you about a new version.

The Install… button asks "Install version X and restart?". After you agree,
the client downloads the file for its system, checks its SHA-256 against the
checksum GitHub publishes, replaces the application and restarts. On macOS it
replaces `BizLink.app`, on Windows the `BizLink` folder, and on Ubuntu and Debian it
installs the package with `pkexec apt-get` (the system asks for your password).
An AppImage replaces its own file, which keeps its name, and asks for no password.
Without write access to the application folder, it offers to download the
file instead. Version 0.6.5 and earlier cannot update themselves.

If an update on Windows was not installed, BizLink says so after the restart; the
reason is in `update.log` in its data folder. Versions up to 0.11.2 could not
replace their folder when started from it and opened the old version again: unpack
the new one from the zip by hand once.
