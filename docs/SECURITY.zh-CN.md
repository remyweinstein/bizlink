# 安全

[Русский](SECURITY.ru.md) · [English](SECURITY.md) · **中文**

供决定是否允许将 BizLink 用于工作帐户的管理员参考：它连接到哪里、如何处理密码、
在电脑上保留什么。内容已对照 0.10.4 版源代码核实。

## 概要

- 没有遥测、广告或分析。本项目没有自己的服务器。
- SIP 登录始终从 TLS 连接开始。系统不信任的证书会被拒绝，也没有“仍然连接”按钮。
  通过 TLS 连接后，您的服务器可以将客户端重定向到未加密的连接（TCP），BizLink 会照做。
- 只有在您要求时才保存密码，并保存在系统的凭据存储中。
- 电脑上的消息记录**未加密**。
- 通过浏览器登录（包括 MFA）是新功能，尚未在真实服务器上验证。
- BizLink 未经过独立的安全审计。[源代码](https://github.com/remyweinstein/bizlink)以 GPLv2+ 许可开放。

## 连接到哪里

| 目标 | 方式 | 用途 |
|---|---|---|
| Skype for Business Server | 基于 TLS 的 SIP，默认端口 5061 | 登录、状态、消息、建立通话 |
| Skype for Business 和 Exchange 的 Web 服务 | HTTPS；查找服务时也会尝试 HTTP，但不发送密码 | 查找服务器、通讯录、日历 |
| 对方或贵组织的 Edge Server | UDP 和 TCP，每次通话选择端口 | 通话、屏幕共享、文件 |
| `login.microsoftonline.com` 和贵组织的 ADFS | HTTPS，仅当 Web 服务要求联合登录或选择“浏览器”方式时 | 登录：使用用户名和密码，或在其自己的页面上 |
| `api.github.com`、`github.com` | HTTPS | 检查更新，并在您同意后下载；语音输入所需的语音模型，同样在您同意后下载 |

可在设置中关闭“自动检查更新”，或设置环境变量 `BIZLINK_NO_UPDATE_CHECK` 来停用更新检查。

## 密码与登录

- “记住密码并自动登录”将密码保存在钥匙串（macOS）、凭据管理器（Windows）或 Secret Service（Linux）中。
  关闭该选项会删除已保存的密码。不启用时，密码仅在程序运行期间保留在内存中。
- 支持 NTLM（第 2 版）、TLS-DSK 和 Kerberos。Kerberos 使用系统票据，无需密码；目前仅在测试服务器上验证过。
- SIP 内的 TLS-DSK 握手使用 TLS 1.2（AES、SHA-256）；如果服务器不支持更新的版本，则使用 1.1 或 1.0。
  不支持在此处仅允许 ECDHE 或仅允许 TLS 1.3 的服务器。
- Web 服务只能通过 HTTPS 获得密码或由其生成的 NTLM 响应。对于来自会议链接、联系人名片或 HTTP 响应的地址，
  只有当它位于您的登录地址或邮件地址的域内，或者是已找到的 Exchange 服务器时，才会发送。
  0.10.3 及更早版本没有此项检查：**请更新**。
- “浏览器”方式（带 PKCE 的 OAuth 2.0）仅通过 HTTPS 打开服务器指定的 ADFS 或 Entra ID 页面。BizLink 不保存您在页面上输入的内容。
  在 macOS 上，页面显示在 BizLink 的窗口中，标题显示其主机名，不保留 cookie；填写组织的应用程序 ID 后，页面在您的浏览器中打开，
  响应发送到 `localhost:47815`。访问令牌只发送给它所对应的 Web 服务。启用“自动登录”时，刷新令牌保存在原本存放密码的位置。令牌不写入日志。
- 没有自己的应用程序 ID 时，BizLink 使用 Microsoft Office 的 ID，因此在 ADFS 或 Entra ID 日志中显示为 Office。
  管理员如需区分或仅允许 BizLink，可单独注册。
- “客户端标识：官方客户端”会发送 Skype for Business 2016 的 User-Agent，默认关闭。它可能绕过客户端版本策略，
  请先询问管理员：最好在策略中允许 `BizLink`。
- 请不要为 BizLink 放宽安全策略：如果策略不允许 BizLink，请使用官方客户端。

## 消息、通话和文件

- 消息在传往服务器途中受 TLS 保护。这不是端到端加密：与官方客户端一样，服务器可以看到消息。
- 通话和屏幕共享使用 SRTP（AES-128）。加密是必需、可选还是关闭，由服务器策略决定。
- 联系人列表中的人发来的 100 MB 以内的文件会**自动接收**到接收文件夹，其他文件需要您同意。
  BizLink 只打开文档、图片、音频和视频；对于其他文件，只显示所在文件夹。
- 只有在您通过 RDP 共享屏幕并点击“允许”之后，对方才能控制您的屏幕。您可以随时收回控制权。剪贴板和磁盘不会共享。
- 只有在您按下录音按钮后才会录制通话。录音不会发送到任何地方，仅在您要求时在电脑上转为文字。开始和停止录音时，BizLink 会在通话的聊天中写明。**通过电话加入、稍后加入或未查看聊天的人看不到**，请您自行告知。
- 语音输入在电脑上识别。录音在识别完成前仅保留在内存中，不写入磁盘，也不会发送到任何地方。
- 链接只在您点击时才会在浏览器中打开。

## 电脑上保留的内容

| 内容 | 位置 | 保护 |
|---|---|---|
| 每个会话最近 200 条消息、500 条通话记录 | 数据文件夹中的 `History` | 未加密；仅文件所有者可读（macOS、Linux） |
| 您粘贴到聊天中的图片 | 数据文件夹中的 `Sent` | 未加密，不会自动删除 |
| 接收的文件 | 您选择的文件夹或“下载” | 普通文件 |
| 您录制的通话及其文字 | 数据文件夹中的 `Recordings` | 未加密，不会自动删除；仅文件所有者可读（macOS、Linux） |
| 语音模型（如已下载） | 数据文件夹中的 `Speech` | 普通文件，不含您的数据 |
| 联系人照片 | 系统缓存文件夹 | 未加密 |
| 协议日志，在 macOS 和 Windows 上默认开启 | `~/Library/Logs/BizLink`、`%LOCALAPPDATA%\BizLink\Logs` | 未加密；不写入密码和 NTLM 会话密钥 |

数据文件夹：macOS 为 `~/Library/Application Support/BizLink/BizLink`，Windows 为 `%APPDATA%\BizLink\BizLink`，
Linux 为 `~/.local/share/BizLink/BizLink`。

请在使用 BizLink 的电脑上启用磁盘加密（FileVault、BitLocker、LUKS）。

**日志属于机密内容。** 其中包含姓名、地址、消息和登录技术数据。程序不会将其发送到任何地方。
请勿将完整日志附加到公开的 issue 中。可在“设置”→“协议日志”中关闭。

## 构建与更新

- 发布版本由 [GitHub Actions](../.github/workflows/build.yml) 从版本标签构建。
- 只有在您同意后才会安装更新，并将其 SHA-256 与 GitHub 提供的值比对。这可以发现损坏的下载，
  但如果项目的 GitHub 帐户被盗用，则无法起到保护作用。
- macOS 版本未经公证，Windows 版本尚未签名，参见 [Code signing policy](code-signing.md)（英文）。

## 允许使用之前

1. 不连接服务器，先体验界面：`--demo`。
2. 如果服务器使用内部 CA，请安装贵组织的根证书。
3. 使用没有特殊权限的单独帐户进行测试。
4. 决定如何处理日志、更新和磁盘加密。

## 报告漏洞

请[在 GitHub 上私下报告](https://github.com/remyweinstein/bizlink/security/advisories/new)：只有项目维护者可以看到。
请勿在公开的 issue 中描述漏洞，也不要附上密码、完整日志或服务器地址。修复只在最新版本中提供。
