# Code signing policy

Windows builds of BizLink are **not signed yet**. SignPath Foundation, which
signs open-source software, has accepted the project, and signing is being set
up. Once the certificate is issued, the following applies to `BizLink.exe` in
[Releases](../../../releases):

> Free code signing provided by [SignPath.io](https://about.signpath.io),
> certificate by [SignPath Foundation](https://signpath.org).

The publisher shown by Windows will then be "SignPath Foundation".

- Only `BizLink.exe` built from this repository is signed. The libraries next to
  it (Qt, GStreamer and others) come from MSYS2 and are not signed by us.
- Release builds are made by [GitHub Actions](../.github/workflows/build.yml)
  from a version tag, on GitHub-hosted runners.
- Every release is approved for signing by hand.

## Roles

- Committers and reviewers: [remyweinstein](https://github.com/remyweinstein).
  Changes from other people are reviewed before they are merged.
- Approvers: [remyweinstein](https://github.com/remyweinstein)

## Privacy policy

BizLink has no telemetry, advertising or analytics, and the project runs no
servers of its own. The program connects to:

- **The servers of your organization**: Skype for Business Server and Exchange,
  found from your SIP address or entered by you. They receive your sign-in,
  status, messages, files and calls, as with any client of these servers, and
  the name and version of the program.
- **The people you talk to**, directly or through your organization's servers,
  for calls, screen sharing and files. Your network address is visible to them.
- **GitHub** (`api.github.com`), shortly after start and then twice a day, to ask
  for the latest version. No account data is sent; GitHub sees your network
  address. A new version is downloaded only when you ask for it. To turn this
  off, clear "Check for updates automatically" in Settings, or set the
  environment variable `BIZLINK_NO_UPDATE_CHECK`.

Links in messages open in your browser only when you click them.

What is kept on your computer: a remembered password in the system credential
store, the message history and call list in files that are not encrypted, and on
macOS and Windows a protocol log without passwords, which can be turned off in
Settings. The log may contain names, addresses and messages; it is never sent
anywhere by the program. See [Using BizLink](usage.md).

## Removing BizLink

On Windows nothing is installed: quit BizLink and delete its folder. The history
and settings stay in your user profile until you delete them.

## Reporting a problem

If a signed file looks wrong or was not made by this project, open an
[issue](../../../issues).
