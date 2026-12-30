# BizLink：适用于 Linux、macOS 和 Windows 的 Skype for Business 客户端

[Русский](README.ru.md) · [English](README.md) · **中文**

**BizLink 是一款开源的 Skype for Business Server（本地部署）桌面客户端。**
如果您的公司仍在使用自建的 Skype for Business 服务器，而您需要在 Linux、Mac 或
Windows 上聊天、通话、共享屏幕和参加会议，BizLink 就是为您准备的。微软没有提供
Linux 客户端，其 Mac 客户端[需要边缘服务器和反向代理](https://learn.microsoft.com/en-us/skypeforbusiness/plan-your-deployment/clients-and-devices/mac-requirements)；
BizLink 则通过 SIP/TLS 直接登录服务器。

它可以替代官方 Skype for Business 客户端，也可以替代 Pidgin 加 SIPE 插件的方案。
它**不支持** Microsoft Teams、个人版 Skype 和已停用的 Skype for Business Online。
BizLink 是非官方客户端，与微软没有关联。

**[下载最新版本](../../releases/latest)** ·
[安装](#安装) · [对比](#对比) · [常见问题](#常见问题)

![BizLink 聊天窗口：联系人列表、在线状态和通话按钮](docs/images/chats-zh-CN.png)

## 功能

- 单人和群组聊天、历史记录、草稿、粘贴图片、文件传输
- 在选中文字上方的菜单中设置粗体、斜体、下划线和删除线
  （以 `*粗体*`、`_斜体_`、`__下划线__`、`~删除线~` 发送）
- “已送达”和“已读”标记：BizLink 用户之间为真实的已读回执；
  对方使用官方客户端时，在对方回复或开始输入后视为已读
- 消息回应：BizLink 用户之间直接显示在消息上，其他人会收到带引用和表情的消息
- BizLink 用户之间可在一小时内编辑和删除已发送的消息，其他人会收到一条新的更正消息
- 语音输入：在您的电脑上把语音转换为文字，不使用云服务
- 可自选接收文件的文件夹
- 联系人、分组、通讯录搜索、联系人名片，含上级和下属（来自 Exchange）
- 在线状态：自己的状态和备注，联系人状态，包括“正在通话”和“正在开会”
- 语音和视频通话、屏幕共享（VbSS）、通过链接加入会议
- 录制通话和会议，并将录音转为文字，显示时间和发言人，在您的电脑上完成，不使用云服务
- 可在直接通话或会议中查看对方从 Skype for Business 共享的单个窗口（RDP）；经对方同意后还可以控制它
- 您的屏幕也可以通过 RDP 显示：对方的程序不接受视频时，或由您选择时。经您允许后对方可以控制屏幕，您可以随时终止
- 来自 Exchange（EWS）的未来 30 天会议及提醒；可安排带 Skype 链接的会议，支持重复和带格式的说明，并可查看参与者是否有空
- 通知，Dock 图标上的未读消息数，断开连接时图标上有标记（macOS）；
  Windows 和 Linux 上，托盘和任务栏图标显示未读消息数，断开连接时托盘图标变灰
- 可自选新消息和来电的提示音
- 关闭按钮默认最小化窗口（Windows 和 Linux 上隐藏到托盘）并保持在线，也可设为退出程序
- 浅色和深色外观、配色主题，以及铺满整个窗口的壁纸和其上的半透明面板
- 从 GitHub Releases 检查并安装更新
- 界面支持中文、英文、德文、西班牙文、法文、葡萄牙文（巴西）和俄文：默认跟随系统语言，可在“设置 → 语言”中更改

## 安装

现成的安装包在 [Releases](../../releases/latest) 中。

| 系统 | 文件 | 安装方法 |
|---|---|---|
| macOS 14+（Apple Silicon） | `BizLink-<版本>-macos-arm64.zip` | 解压后将 `BizLink.app` 移到“应用程序”。该版本未经公证：首次运行时请右键点击 → “打开”。 |
| Windows 10/11 x64 | `BizLink-<版本>-windows-x64.zip` | 将 `BizLink` 文件夹解压到任意位置并运行 `BizLink.exe`，无需安装。 |
| Ubuntu 24.04 x64 | `bizlink_<版本>_amd64.deb` | `sudo apt install ./bizlink_<版本>_amd64.deb`。Qt、GStreamer 和 TLS 模块会从 Ubuntu 软件源安装。 |
| Ubuntu 26.04 x64 | `bizlink_<版本>_amd64-ubuntu26.04.deb` | 使用此文件，方法相同。 |
| Debian 13 x64 | `bizlink_<版本>_amd64-debian13.deb` | 使用此文件，方法相同。 |
| Linux x64，免安装 | `BizLink-<版本>-x86_64.AppImage` | 单个文件，内含 Qt 和编解码器，不向系统安装任何内容。见下文。 |

AppImage 需要 glibc 2.35 或更高版本：Ubuntu 22.04、Debian 12、Fedora 36 及更新的系统。
请将文件放在固定位置（例如 `~/Applications`），允许其运行（属性 → 作为程序执行，或
`chmod +x BizLink-*.AppImage`），然后打开。运行和更新都不需要密码。如果提示缺少 FUSE，
请使用 `--appimage-extract-and-run` 参数启动。删除该文件即可卸载 BizLink。

由于程序未签名，Windows 可能会显示 SmartScreen 警告：点击“更多信息”→“仍要运行”。
参见 [Code signing policy](docs/code-signing.md)（英文）。

如需在没有服务器的情况下体验演示模式，请使用 `--demo` 参数启动客户端，
或在登录界面按 Ctrl+D（Mac 上为 ⌘D）。

BizLink 会检查新版本，并在您同意后安装，见[更新](docs/usage.zh-CN.md#更新)。

## 对比

核对时间：2026 年 12 月。

| | BizLink | 微软 Skype for Business 客户端 | Pidgin + SIPE 插件 |
|---|---|---|---|
| Linux | Ubuntu 24.04 和 26.04、Debian 13；其他系统使用 AppImage，x64 | 不支持 | 支持 |
| macOS | 14+，Apple Silicon | [支持](https://learn.microsoft.com/en-us/skypeforbusiness/plan-your-deployment/clients-and-devices/mac-requirements)，需要边缘服务器和反向代理 | Pidgin 不支持；SIPE 有 Adium 插件 |
| Windows | 10/11 x64，无需安装 | [支持](https://learn.microsoft.com/en-us/skypeforbusiness/plan-your-deployment/clients-and-devices/windows-requirements) | 支持 |
| 单人和群组聊天 | 支持 | 支持 | 支持 |
| 语音和视频通话 | 支持 | 支持 | 支持，取决于插件的构建选项 |
| 屏幕共享 | 支持 | 支持 | 支持，取决于插件的构建选项 |
| Exchange 日历 | 未来 30 天的会议、安排会议和提醒 | 支持 | 用于在线状态 |
| Kerberos / 单点登录 | Kerberos，使用系统票据 | 支持 | 支持，取决于系统 |
| 许可证 | GPLv2+，开源 | 专有 | GPLv2+，开源 |
| 维护情况 | 新版本见 [Releases](../../releases) | 2016 和 2019 客户端[已于 2025 年 10 月 14 日终止支持](https://techcommunity.microsoft.com/blog/skype_for_business_blog/support-for-skype-for-business-server-2015-and-skype-for-business-server-2019-en/4460729)；[Mac 客户端](https://www.microsoft.com/en-us/download/details.aspx?id=54108)于 2026 年 8 月更新 | 最新版本 [1.25.0](https://sipe.sourceforge.io/) 发布于 2019 年 10 月 |

需要厂商支持时，请选择官方客户端；需要在一个窗口中使用多个聊天网络时，
请选择 Pidgin。

## 常见问题

### Linux 上有 Skype for Business 客户端吗？

微软没有提供。BizLink 为 Ubuntu 24.04、Ubuntu 26.04 和 Debian 13（x64）提供 `.deb` 软件包，支持聊天、
语音和视频通话、屏幕共享以及 Exchange 会议。对于 glibc 2.35 或更高版本的其他发行版，
可使用 AppImage：单个文件，无需安装；我们在 Fedora 43 上启动过它。

### BizLink 支持 Microsoft Teams 或 Skype for Business Online 吗？

不支持。它只能连接公司自建的 Skype for Business Server。Skype for Business Online
已于 2021 年停用，而 Teams 使用不同的协议。

### BizLink 与 Pidgin 加 SIPE 有什么区别？

BizLink 的信令使用同一个 SIPE 1.25.0 核心，并作了自己的修改；此外还有自己的界面、通话、
以视频流方式共享屏幕、Exchange 会议列表，以及三个系统的现成安装包。Pidgin 支持其他
聊天网络，BizLink 不支持。

### BizLink 能在 Intel Mac 上运行吗？

现成的安装包仅适用于 Apple Silicon。Intel Mac 用户可以按照[构建指南](docs/building.zh-CN.md)
从源代码构建，需要 macOS 14 或更高版本。这样构建的程序会提示新版本，但不会自动安装。

### 可以使用 Kerberos 或单点登录吗？

支持 Kerberos：在“高级”→“身份验证”中选择它，BizLink 就会使用计算机的域帐户登录，无需密码。
计算机需要有 Kerberos 票据并能访问域控制器，因此在公司外通常需要 VPN。此功能已在测试用的
Kerberos 服务器上验证，尚未在真实的 Skype for Business Server 上验证。通过浏览器登录（ADFS、Entra ID、MFA）
请在同一处选择“浏览器”；此功能是新增的，[尚未在真实服务器上验证](docs/usage.zh-CN.md)。其他情况下使用 SIP 地址、密码以及必要时的域登录名（`DOMAIN\user`），
认证方式为 NTLM 或 TLS-DSK。

### 密码和消息保存在哪里？

记住的密码保存在钥匙串、Windows 凭据管理器或 Linux 的 Secret Service 中。每个会话的
最近 200 条消息和 500 条通话记录以 JSON 文件保存在您的电脑上，**未加密**。您录制的通话及其文字也保存在您的电脑上，未加密。详见
[使用 BizLink](docs/usage.zh-CN.md)和[安全](docs/SECURITY.zh-CN.md)。

### 没有服务器也能试用吗？

可以。使用 `--demo` 参数启动，或在登录界面按 Ctrl+D（Mac 上为 ⌘D）。联系人、回复、
通话和会议都在您的电脑上模拟。

## 已知限制

- 通过浏览器登录（ADFS、Entra ID、MFA）时没有 Exchange 日历；在 Windows 和 Linux 上需要管理员提供的应用程序 ID。
- 以视频方式传来的屏幕无法控制。BizLink 自身共享整个屏幕，而非单个窗口：以视频流（VbSS）共享时他人无法控制；如果您选择 RDP 或对方的程序拒绝视频，则使用 RDP。
- 要允许他人控制您的屏幕：在 macOS 上需在“隐私与安全性 → 辅助功能”中允许 BizLink；在 Windows 上，以管理员身份运行的程序窗口不受对方控制；在使用 Wayland 的 Linux 上，请在共享前勾选控制选项，系统随后会询问是否允许使用鼠标和键盘。
- 控制对方屏幕时，输入的字母取决于对方电脑所选的键盘布局；⌘ 在那里相当于 Ctrl。
- RDP 可能无法经由 Edge 连接（libnice 不中继 ICE-TCP）。
- 在会议中查看屏幕时，服务器会改用 RDP 而非视频向所有人显示，与任何不支持视频共享的观看者相同。
- macOS 压缩包仅适用于 Apple Silicon（Intel Mac 请[从源代码构建](docs/building.zh-CN.md)），Linux 软件包仅适用于 x86_64。
- 除非设置了签名机密（见[构建](docs/building.zh-CN.md)），macOS 和 Windows 版本未经公证，
  也未使用开发者证书签名。
- 如果服务器证书来自内部 CA，系统必须信任该组织的根证书
  （见[证书](docs/usage.zh-CN.md#证书)）。

## 文档

- [使用 BizLink](docs/usage.zh-CN.md)：登录、聊天、文件、会议、日志、更新
- [构建](docs/building.zh-CN.md)：macOS、Ubuntu 和 Windows、测试、项目结构
- [命令行客户端](docs/cli.zh-CN.md)：`sfb-cli` 和连接诊断工具 `sfb-smoke`
- [安全](docs/SECURITY.zh-CN.md)：连接、密码、电脑上的数据、报告漏洞
- [Code signing policy](docs/code-signing.md)：签名与隐私（英文）

## 许可证

GPLv2+，见 [LICENSE](LICENSE)。界面基于 Qt 6 和 QML，信令基于
[SIPE](https://sipe.sourceforge.net/) 1.25.0。通过 RDP 共享的屏幕由以下组件显示：
[FreeRDP](https://www.freerdp.com/)（Apache-2.0）。语音识别使用
[whisper.cpp](https://github.com/ggml-org/whisper.cpp)（MIT）。
