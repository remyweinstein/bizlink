# Using BizLink

[Русский](usage.ru.md) · **English** · [中文](usage.zh-CN.md) · [README](../README.md)

Signing in, chats, files, meetings, updates, and where BizLink keeps its data.

- In demo mode, contacts, replies, calls and meetings are simulated locally.
  On the sign-in screen, open it from the right-click menu on the logo or with
  Ctrl+D (⌘D on a Mac). To connect, start the client without `--demo` and
  enter your SIP address and password. Under "Advanced" you can set the domain
  login, the server, the TLS port and the authentication method. An empty
  server field turns on auto-discovery: BizLink tries several addresses of the
  domain in turn, which can take up to a minute. If the network blocks them, enter
  the server and the port by hand.
- "Kerberos" as the authentication method signs in with the domain account of the
  computer: no user name or password is asked for, and the Exchange calendar uses
  the same ticket. On macOS and Linux check the ticket with `klist` and get one
  with `kinit user@DOMAIN`. "Sign in automatically" then keeps no password.
- "Browser" as the authentication method opens the sign-in page of the organization (ADFS or Entra ID), with a second
  factor if it asks for one. The server must have modern authentication (OAuth) on; if not, BizLink says so. On macOS nothing
  else is needed. On Windows and Linux, and wherever Microsoft Office is not allowed as an application, the administrator
  registers BizLink as a public (native) client with the redirect address `http://localhost:47815` and access to the web
  services of Skype for Business (`https://<web services host>/`), and gives you its ID for the "Application ID" field.
  There is no Exchange calendar with this method yet. It has not been checked with a real Skype for Business Server.
- "Introduce itself as" (also in Settings) is for servers that let in only the clients they know: "Official client" sends
  the name and version of Skype for Business 2016. It works from the next sign-in. Other BizLink users then take you for a
  Skype user: you get no read receipts from them, and their reactions come as text. Ask the administrator first.
- When "remember password" is on, Qt keeps its own entry in Keychain,
  Windows Credential Manager or Secret Service. Signing out explicitly turns
  off automatic sign-in.
- Click a contact to see the card, double-click to chat. Ctrl+F or ⌘F searches
  the list, Ctrl+Shift+F or ⌘⇧F searches messages; search is also in the
  right-click menu on a contact's name. Your photo is at the
  top of the left pane: click it to change your status or note (Enter saves
  the note). The Theme and Settings buttons are at the bottom; Theme
  switches light and dark, and its right-click menu has "Like the system".
  Enter sends a message, Shift+Enter adds a line. Hover over the send time to
  see the SIP confirmation; a message that timed out gets a "?" mark and is
  not resent automatically: it may have been delivered, and a late confirmation
  replaces the mark. The Help menu has About BizLink with the version,
  the protocol log, the update check and the list of all versions.
- A contact in a call shows as "On the phone", in a conference as "In a
  conference". While you share your screen, the client publishes the
  presenting status at the Do not disturb level; your previous status comes
  back when sharing ends. This can be switched off in the settings, under Status.
- Under Status you also set after how many minutes without the keyboard and the mouse you show as inactive, and
  after how many more as away (15 and 15 at first). Only "Available" changes so, "Busy" and "Do not disturb" stay.
  While your display is duplicated, on a projector for one, your status is Do not disturb; this can be switched off too.
- The card of a contact shows their manager. A click on "Organization" opens all the
  managers above, the person with an arrow under "Same manager" (a click on that
  title opens all the colleagues) and the employees. A click on a person opens their card. The data comes from Exchange;
  without it the card has no such section.
- The contacts have three views: Groups, Status (the available first, then busy, do
  not disturb, away and offline; everyone once) and Relationships, by privacy level.
- An arrow in a purple circle on the photo means the person is out of office: an automatic
  reply is on in Outlook, or the calendar says so. A dot of the same colour stands before the text
  of the reply. Someone who is available or busy keeps the usual status, "Out of office" is in its tooltip.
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
  the right, about 230 MB an hour. BizLink writes in the chat of the call
  when you begin the recording and when you stop it. Those who came by phone or joined later do not see it: tell them.
- "Transcribe" beside a recording turns it into text on this computer, with the speech model
  and the language of the voice input. The text shows the time and who spoke: you and the
  other person, and in a conference the people by name, as far as the server told who was
  speaking. It can be copied or saved as a Word document or plain text; in BizLink it is
  deleted together with the recording. The program makes mistakes: check what matters by the sound.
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
  active chat, received files, and meetings: once, at the reminder
  time set in Exchange. A meeting without a reminder there gets no notification.
  Clicking a notification opens the chat or meeting. On macOS, allow BizLink
  notifications at the first sign-in. For people hard of hearing, the settings have loud
  sounds: "Loud signal" and "Loud two-tone" for messages, "Loud telephone" and "Loud melody"
  for calls. On Windows, the tray icon leads to the last notification.
- Your status is shown on the BizLink icon: in the Dock on macOS, on the taskbar and in the
  tray on Windows, in the tray on Ubuntu.
- While there are unread messages, on Windows and Linux a red circle with their number takes the
  place of the status (more than nine is "9+", the tooltip of the tray icon has the exact number).
  On Windows the taskbar button flashes with a notification and stays lit until you open the
  window. On Linux the dock shows the number too, where the desktop can do it (Ubuntu, KDE), and
  the desktop itself draws attention to the window.
- On Windows and Linux the close button hides the window in the tray. A click on the tray icon or
  starting BizLink again brings it back. On a desktop without a tray the window is minimized.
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
- The Meetings tab shows the next 30 days. The client also matches the names
  of audio conferences in the call log and chats against the calendar for the
  previous seven days. The EWS address must use HTTPS and match the SIP domain
  or a subdomain of it. Links in invitation text depend on the platform.
- The bar on the left and the label in the list of meetings tell the kind of the entry: blue is a "Skype meeting",
  purple a "Meeting" without a Skype link, orange "Personal", an entry with nobody invited. The time of a
  meeting in progress is green. An outlined bar means that the invitation is not accepted: a reply
  is requested, tentative or declined. The ↻ icon marks a meeting of a series.
- The card of a meeting answers its invitation: "Accept", "Tentative" or "Decline" with a comment. Exchange
  sends the answer to the organizer by mail. For a meeting of a series the answer is for the chosen day only.
  Exchange removes a declined meeting from the calendar.
- The card of a meeting shows the pictures of its invitation, those in the text and attached ones,
  below the text. Pictures the text loads from the internet are not shown.
- "Start a meeting" in the Meetings tab opens a new Skype meeting at once, with or without audio.
  Invite people with the "Add a participant" button in its header or by its link. It does not
  appear in the calendar.
- "Schedule" in the Meetings tab makes a meeting for later: the subject, the day and time, the place, the people,
  the repetition with its last day, the reminder, how the time is shown to others, and a description with formatting (fonts,
  colours, lists; pictures cannot be put in). With "Skype meeting" on, BizLink creates one on the server and puts its link in your Exchange
  calendar; without it the meeting is an ordinary one. Naming a place turns it off, and you can turn it on again.
  "Mark as private" gives the entry the private mark of Exchange: those who can see your calendar usually see only that the time is taken.
  "Ask for a reply to the invitation" tells the people that an answer is expected; Exchange cannot make them answer.
  Exchange tells whether the people added are free: the dot at the name is green, orange (tentative), red (busy) or purple (out of office),
  and their busy time is in its tooltip. A click on the name opens their day: a click on a free hour there moves the meeting to it, the arrows change the day. Grey means that Exchange gave no data. For a repeated meeting only the first day is checked.
  Exchange sends the invitations. The link lets in people with an account
  in your or a partner organization, not guests without one. To move or cancel the meeting use Outlook or the web mail. When BizLink says that Exchange
  did not confirm the meeting, look in the calendar first: a second try could invite everybody twice.
- "Participants and actions" in the header of a meeting and on the call bar lists who is there and
  invites by email. Presenters can also mute one person or everyone (they can unmute themselves),
  change roles, remove people and lock the meeting for newcomers.
- "Join by link" in the Meetings tab joins a Skype meeting by the address from its invitation,
  with or without audio. A link to such a meeting in a message opens the same question,
  which can also open it in the browser.
- The chain button in the header of a meeting or a group chat and on the call bar copies the
  link to invite others by; the card of a meeting has "Copy the link". When the server gave no
  web address, a `conf:` address is copied: BizLink and Skype for Business open it, a browser does not.
- BizLink opens `conf:` links from the browser and mail: it asks how to join, or, if you are
  not signed in yet, asks right after you are. On macOS and with the `.deb` package this works at
  once; on Windows and for the AppImage turn on "Open meeting links in BizLink" in the settings.
  On a Mac with Skype for Business, BizLink takes the links at its first start; turn the same
  setting off to give them back. If Skype for Business is installed on Windows or Linux too,
  choose the program for the links in the system settings.
- A meeting or a group chat you have left stays in the list. "Return to the meeting" in
  its header joins it again, and people can be added there as before. The server
  keeps such meetings for a limited time; if it is gone, BizLink says so.
- Contacts tell their status as it changes. For people outside the contact list
  (conversations, search results) BizLink asks the server when you open or find
  them and then once a minute.
- A small phone by a name in the chats, contacts and the chat header: the person is in the
  mobile app. The server says so; of several devices it names the one whose status it shows.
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
- Editing and deleting a sent message: right-click it, then "Edit" or "Delete for
  both". It works in one-to-one chats, for text sent less than an hour ago. If
  the other person uses BizLink too, the message changes on both sides. An edited message is marked "edited", a deleted one
  leaves "Message deleted" on both sides. "…" next to the time: not confirmed yet. A change
  opens no conversation by itself: it goes out with the next message either of you sends
  (within seven days of the changed one). A version without editing never confirms it. A red "!": the other side did not accept it
  and still has the earlier text. This does not take back what was read, copied or shown
  in a notification, nor what the server archives. The official client
  cannot change a message: "Edit" sends the person a new one, "Correction: …", and
  only your copy changes; there is no "Delete for both". A red "!" then means the correction was not
  delivered. Messages in group chats cannot be edited.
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
