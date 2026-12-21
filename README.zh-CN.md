# BizLink

[Русский](README.ru.md) · [English](README.md) · **中文**

适用于 Windows、Ubuntu 和 macOS 的非官方 **Skype for Business Server**（本地部署）客户端。
界面基于 Qt 6 和 QML，信令基于 [SIPE](https://sipe.sourceforge.net/) 1.25.0。
本项目采用 GPLv2+ 许可证（见 `LICENSE`）。

## 功能

- 单人和群组聊天、历史记录、草稿、粘贴图片、文件传输
- 在选中文字上方的菜单中设置粗体、斜体、下划线和删除线
  （以 `*粗体*`、`_斜体_`、`__下划线__`、`~删除线~` 发送）
- “已送达”和“已读”标记：BizLink 用户之间为真实的已读回执；
  对方使用官方客户端时，在对方回复或开始输入后视为已读
- 可自选接收文件的文件夹
- 联系人、分组、通讯录搜索、联系人名片
- 在线状态：自己的状态和备注，联系人状态，包括“正在通话”和“正在开会”
- 语音和视频通话、屏幕共享（VbSS）、通过链接加入会议
- 来自 Exchange（EWS）的未来一周会议及提醒
- 通知，Dock 图标上的未读消息数，断开连接时图标上有标记（macOS）；
  Windows 和 Ubuntu 上托盘图标变灰
- 可自选新消息和来电的提示音
- 关闭按钮可退出程序，或最小化窗口并保持在线
- 浅色和深色外观、配色主题，以及铺满整个窗口的壁纸和其上的半透明面板
- 从 GitHub Releases 检查并安装更新
- 界面支持中文、英文和俄文：默认跟随系统语言，可在“设置 → 语言”中更改

## 安装

现成的安装包在 [Releases](../../releases/latest) 中。

| 系统 | 文件 | 安装方法 |
|---|---|---|
| macOS 14+（Apple Silicon） | `BizLink-<版本>-macos-arm64.zip` | 解压后将 `BizLink.app` 移到“应用程序”。该版本未经公证：首次运行时请右键点击 → “打开”。 |
| Windows 10/11 x64 | `BizLink-<版本>-windows-x64.zip` | 将 `BizLink` 文件夹解压到任意位置并运行 `BizLink.exe`，无需安装。 |
| Ubuntu 24.04 x64 | `bizlink_<版本>_amd64.deb` | `sudo apt install ./bizlink_<版本>_amd64.deb`。Qt、GStreamer 和 TLS 模块会从 Ubuntu 软件源安装。 |

由于程序未签名，Windows 可能会显示 SmartScreen 警告：点击“更多信息”→“仍要运行”。

如需在没有服务器的情况下体验演示模式，请使用 `--demo` 参数启动客户端，
或在登录界面按 Ctrl+D（Mac 上为 ⌘D）。

### 更新

客户端在启动 15 秒后检查[最新版本](../../releases/latest)，之后每 12 小时检查一次。
可以在“设置 → 更新”中关闭自动检查；手动检查请使用“帮助 → 检查更新…”。
有新版本时，左侧面板底部会显示提示条。

“安装…”按钮会询问“安装版本 X 并重新启动？”。同意后，客户端会下载适用于当前系统的文件，
与 GitHub 公布的 SHA-256 校验和进行比对，替换应用程序并重新启动。在 macOS 上替换
`BizLink.app`，在 Windows 上替换 `BizLink` 文件夹，在 Ubuntu 上通过 `pkexec apt-get`
安装软件包（系统会要求输入密码）。如果没有应用程序所在文件夹的写入权限，则改为提供下载。
0.6.5 及更早的版本无法自动更新。

## 桌面客户端

### 构建

需要 CMake、Ninja、Python 3、下一节中的可移植核心依赖，以及包含 Quick、Controls、
Layouts、Shapes、Widgets、Network 和 Test 模块的 Qt 6.4+。三个平台的 CI 脚本见
[portable.yml](.github/workflows/portable.yml)。

**Apple Silicon 上的 macOS 14+**。安装 Xcode、`pkgconf` 和 Qt 6.8.3。
如果 SDK 不在 `.build/qt` 中，请通过 `QT_ROOT_DIR` 指定其路径。

```sh
scripts/build-deps.sh   # 仅需一次：将依赖库构建到 deps/prefix
scripts/make-app.sh     # .build/desktop/gui/BizLink.app
scripts/make-release.sh # dist/BizLink-<版本>-macos-arm64.zip
```

[发布构建](.github/workflows/build.yml)为三个系统生成安装包：包含 Qt 和依赖库的 macOS
压缩包（`scripts/make-release.sh`）、包含全部 DLL 以及 Qt 和 GStreamer 插件的 Windows
便携文件夹（`scripts/bundle-windows.py`），以及 Ubuntu 的 `.deb` 软件包
（`scripts/make-deb.sh`）。与 [`gui/apple/Info.plist`](gui/apple/Info.plist) 中版本一致的
`vX.Y.Z` 标签会将这三个文件发布到 [Releases](../../releases)。手动运行该 workflow
只会生成构建产物，不会发布。macOS 压缩包默认使用 ad hoc 签名，未经公证。
应用程序标识符为 `ru.sfbmac.BizLink`。

如果仓库设置了 `BIZLINK_WIN_SIGN_PFX`（`.pfx` 格式的 Authenticode 证书，base64）和
`BIZLINK_WIN_SIGN_PASSWORD` 机密，`BizLink.exe` 会被签名；否则不签名。本地构建时，
`scripts/sign-windows.sh` 使用相同的变量签名（`BIZLINK_WIN_SIGN_PFX` 为 `.pfx` 的路径），
需要 `osslsigncode`。公司自有 CA 颁发、并通过组策略在电脑上受信任的证书可以在公司内消除
“未知发布者”；SmartScreen 和智能应用控制只信任公共 CA。

在 macOS 上，客户端默认使用 Network.framework 以及原生的通话、文件、视频和 Exchange 模块。
`-DBIZLINK_APPLE_MEDIA=OFF` 会切换到使用 GIO TLS 的基础版本；该版本和命令行客户端的
TLS 设置见下文。

**Ubuntu 24.04**。除核心依赖外，还需安装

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

在 Wayland 下共享屏幕需要可用的 ScreenCast 门户和 PipeWire；在 X11 下使用 ximagesrc。
Linux 上的空闲检测依赖 GNOME Mutter。保存密码需要 Secret Service。

**Windows x64**。在 MSYS2 CLANG64 中安装 CI 中 Windows 任务列出的软件包。
语音、视频和屏幕共享还需要 GStreamer 的 good、bad、ugly 和 libav 插件，
包括 x264enc、avdec_h264 和 d3d11screencapturesrc。

```sh
export OPENSSL_MODULES="$(cygpath -m /clang64/lib/ossl-modules)"
cmake -G Ninja -S . -B .build/desktop -DBIZLINK_GUI=ON -DCMAKE_C_COMPILER=clang -DBIZLINK_GSTREAMER=ON
```

在 Windows 和 Ubuntu 上，不启用 `BIZLINK_GSTREAMER` 时构建的客户端不包含通话、
屏幕共享和文件传输。在所选平台上完成构建：

```sh
cmake --build .build/desktop
ctest --test-dir .build/desktop --output-on-failure
```

| 系统 | 不连接服务器运行 |
|---|---|
| macOS | `open -n .build/desktop/gui/BizLink.app --args --demo` |
| Ubuntu | `.build/desktop/gui/BizLink --demo` |
| Windows（CLANG64） | `.build/desktop/gui/BizLink.exe --demo` |

### 使用客户端

- 在演示模式下，联系人、回复、通话和会议均在本地模拟。在登录界面，可通过右键点击徽标
  打开的菜单或按 Ctrl+D（Mac 上为 ⌘D）进入演示模式。要连接服务器，请不带 `--demo`
  启动客户端，输入 SIP 地址和密码。在“高级”中可以设置域登录名、服务器、TLS 端口和
  认证方式。服务器字段留空时启用自动发现。
- 开启“记住密码”后，Qt 会在钥匙串、Windows 凭据管理器或 Secret Service 中保存
  自己的条目。主动退出登录会关闭自动登录。
- 单击联系人查看名片，双击开始聊天。Ctrl+F 或 ⌘F 搜索列表，Ctrl+Shift+F 或 ⌘⇧F
  搜索消息；也可以在联系人姓名的右键菜单中搜索。点击自己的状态即可更改。“主题”和
  “退出”按钮位于左侧面板底部；“主题”切换浅色和深色，其右键菜单中有“跟随系统”。
  点击自己的名字也可以更改外观或退出。Enter 发送消息，Shift+Enter 换行。将鼠标悬停在
  发送时间上可以看到 SIP 确认；超时的消息会标记为“?”，不会自动重发。“帮助”菜单中有
  显示版本的“关于 BizLink”、协议日志、检查更新和全部版本列表。
- 正在通话的联系人显示为“正在通话”，正在开会的显示为“正在开会”。在您共享屏幕期间，
  客户端会以“请勿打扰”级别发布演示状态；共享结束后恢复原来的状态。
- 连接期间，客户端会通知不在当前可见聊天中的消息、收到的文件，以及开始前五分钟的会议。
  点击通知会打开对应的聊天或会议。在 macOS 上，请在首次登录时允许 BizLink 的通知。
  在 Windows 上，托盘图标会打开最近的一条通知。
- 在单人聊天中，用 ⌘V 或 Ctrl+V 粘贴图片并确认发送。PNG 保存在应用数据的 `Sent`
  文件夹中；其他已发送的文件从原位置打开。点击缩略图放大图片，点击文件名打开文档，
  其他类型的文件则打开所在文件夹。右键菜单中可以打开文件夹或复制路径。
- 始终自动接收文件。来自联系人、大小在 1 字节到 100 MiB（含）之间的文件保存到“下载”
  文件夹中的 `BizLink`；其他情况客户端会先询问。收到的文件不会自动打开。
- “会议”选项卡显示未来七天的会议。客户端还会将通话记录和聊天中音频会议的名称与前七天
  的日历进行匹配。EWS 地址必须使用 HTTPS，并且与 SIP 域或其子域一致。邀请正文中的
  链接支持情况因平台而异。
- 每个单人会话的最近 200 条消息和 500 条通话记录以未加密的本地 JSON 按配置文件保存在
  `AppDataLocation/History` 中。草稿和群聊仅保存在内存中。诊断日志可能包含对方的姓名和地址。
- 在 macOS 和 Windows 上，客户端始终写入用于问题报告的协议日志（已去除密码和令牌）：
  `~/Library/Logs/BizLink/sipe.log` 和 `%LOCALAPPDATA%\BizLink\Logs\sipe.log`。
  上一次启动的日志保存为 `sipe.prev.log`。

测试还会检查：以明文 SIP 而非 TLS 应答时拒绝连接、示例 Exchange XML 的处理以及界面场景。
`BIZLINK_TEST_CODECS` 选项会增加使用合成音频和视频的检查。真实设备、企业 Exchange、
经由 Edge 的穿透以及与对方客户端的兼容性需要在目标系统上验证。

## 可移植核心和命令行客户端

CMake 会构建 `bizlink_core` 库、交互式客户端 `sfb-cli` 和诊断工具 `sfb-smoke`，
不依赖 Swift 和 Apple 框架。

### 依赖

- Ubuntu 24.04 — `sudo apt install build-essential cmake ninja-build pkg-config libglib2.0-dev libssl-dev libxml2-dev glib-networking python3`。
- macOS — 需要 CMake、Ninja、Python 3 和 pkgconf。运行 `scripts/build-deps.sh` 后，
  在用 CMake 构建前执行 `source scripts/env.sh`。如需 TLS，先运行一次
  `scripts/build-portable-tls.sh`，之后在每个新终端中于项目根目录执行
  `source scripts/portable-env.sh`。它会加载 `.build` 中的 GIO OpenSSL 模块以及
  `/etc/ssl/cert.pem` 中的根证书。可通过 `SSL_CERT_FILE` 指定自己的 PEM 格式受信任根证书。
- Windows — 使用 MSYS2 CLANG64 终端。软件包列表和 `OPENSSL_MODULES` 设置见
  [portable.yml](.github/workflows/portable.yml)。

### 构建和测试

```sh
cmake -G Ninja -S . -B .build/portable
cmake --build .build/portable
ctest --test-dir .build/portable --output-on-failure
```

测试会在空闲端口上启动本地 SIP 服务器。收到 401 后，服务器检查重发的 REGISTER 中是否带有
NTLM 头，并模拟 200 或 403 应答。另一个测试向客户端发送本地 MESSAGE，并检查文本和
200 OK 确认。本地测试不检查密码和 TLS。`tcp` 模式仅允许用于 127.0.0.1，且始终使用测试密码。

### 交互式客户端

在 macOS 或 Ubuntu 上构建后，可以试试 `scripts/bizlink --demo`。在 Windows 上，从 MSYS2
UCRT64 终端运行 `.build/portable/sfb-cli.exe --demo`。演示模式无需网络和账号。示例会话：

```text
/contacts
/chat anna@example.org
你好！
/history
/back
/quit
```

在 macOS 或 Ubuntu 上连接正式服务器时，请使用下面的命令，并替换为您自己的地址和登录名。
如果登录名与 SIP 地址相同，可以省略 `SFB_LOGIN`。

```bash
SFB_LOGIN='DOMAIN\user' scripts/bizlink user@example.org sip.example.org 5061
```

该脚本会在不回显的情况下询问密码，并通过环境变量 `SFB_PASSWORD` 传给客户端。
要在任意平台上直接运行，请在当前会话中设置该变量，然后执行
`.build/portable/sfb-cli user@example.org sip.example.org 5061 tls`。
登录需要已配置的 GIO TLS 模块。客户端会连接到指定的服务器并异步加载联系人。

**默认情况下，发送消息和正在输入提示处于关闭状态。** 打开的聊天中输入的文本和 `/send`
命令只会替换该联系人的本地草稿；在演示模式下会出现模拟回复。历史记录在当前会话中每位
联系人最多保存 200 条消息。退出时，历史记录和草稿会从内存中清除；文本可能仍留在终端的
滚动记录中。

如需单次发送，请使用 `--send-once` 参数和准确的联系人地址启动客户端。直接运行时，请先按
上文设置 `SFB_PASSWORD`、`SFB_LOGIN` 和 TLS。

```bash
.build/portable/sfb-cli --send-once colleague@example.org user@example.org sip.example.org 5061 tls
```

联系人加载完成后，用 `/status colleague@example.org` 检查地址。只有明确的
`/send colleague@example.org 文本` 才会发送消息。该地址必须在联系人或收到的会话中；
普通文本仍作为草稿。每个会话只允许尝试一次，失败也算一次。SIP 200 应答只确认消息在协议层
已被接收，并不表示已读。没有收到确认时，客户端不会重发文本。

| 命令 | 作用 |
|---|---|
| `/contacts [文本]` | 显示列表，或按姓名、地址的一部分查找联系人 |
| `/status [地址]` | 显示自己或联系人的状态 |
| `/chats` | 显示会话、未读消息和草稿 |
| `/chat 地址` | 从联系人或收到的会话中打开聊天 |
| `/history [地址]` | 查看当前聊天或指定地址的历史记录 |
| `/send 地址 文本` | 草稿、演示模式下的本地回显，或配合 `--send-once` 的单次发送 |
| `/draft`, `/discard` | 查看或删除当前聊天的草稿 |
| `/back` | 退出聊天 |
| `/help`, `/quit` | 显示帮助或结束会话 |

### 使用 sfb-smoke 诊断连接

TLS 需要已安装的 GIO TLS 实现（例如 glib-networking）和受信任的服务器证书；NTLM 需要
OpenSSL 3 legacy 模块。可以在单独的 Bash 会话中输入密码，而不保存到命令历史中：

```bash
read -rsp 'SfB 密码> ' SFB_PASSWORD
echo
printf '%s\n' "$SFB_PASSWORD" | .build/portable/sfb-smoke --password-stdin \
    --watch 25 --summary user@example.org sip.example.org 5061 tls
unset SFB_PASSWORD
```

不带 `--watch` 时，客户端在注册后退出。使用 `--watch N` 时，它会监听事件 N 秒，然后注销。
`--summary` 会隐藏姓名和收到消息的文本。在最后一行中，`contacts` 是不重复的 SIP 地址数，
`with_status` 是其中已获得状态的数量，`incoming` 是单人消息数。不带 `--summary` 时，
终端会显示联系人、状态和收到消息的内容。

如果登录名与 SIP 地址不同，请将环境变量 `SFB_LOGIN` 设置为 `DOMAIN\user` 格式。
退出码：0 注册成功，1 初始化错误，2 参数错误，3 连接或注册错误，4 超过 20 秒。

在可移植版本中，请在 GLib 主线程上只使用一个客户端。在事件处理函数之外调用 API，
并保持默认的 `GMainContext` 运行。通话、屏幕共享和文件传输暂不可用。

## 项目结构

```
vendor/sipe/            SIPE 1.25.0 核心，除 vendor/README.vendor 中列出的修改外未作改动
Sources/CSipe/
  include/csipe.h       C API（事件和命令）
  config/config.h       替代 autotools 生成的 config.h
  backend/              macOS 上的 sipe-backend.h 实现：
    sfb-client.c          生命周期、事件、状态、即时消息、聊天、搜索、标记
    sfb-net.c             基于 Network.framework 的 TCP/TLS、通过 dnssd 的 DNS SRV、GCD 定时器
    sfb-buddy.c           联系人列表、联系人信息、MIME multipart
    sfb-media.c           通话、视频、ICE（libnice）、SRTP（libsrtp2）
    sfb-audio.c           音频（VoiceProcessingIO）、G.722 / G.711
    sfb-ft.c              文件传输
    sfb-appshare.c        屏幕共享
Sources/SfbKit/         macOS 上视频、日历和钥匙串的适配层
gui/                    Qt/QML 界面和平台适配层
portable/               可移植的 SIPE 后端和命令行客户端
```

原生 macOS 后端在串行 GCD 队列上运行 SIPE。可移植后端使用 GLib 主循环。

TLS 使用系统信任存储进行验证。如果服务器证书来自内部 CA，请将组织的根证书安装到
“钥匙串访问”中并设为信任。

## 已知限制

- 不支持 Kerberos/SSO。
- 屏幕共享的 RDP 通道无法经由 Edge 连接（libnice 不中继 ICE-TCP）；屏幕以视频流传输。
- macOS 压缩包仅适用于 Apple Silicon，Ubuntu 软件包仅适用于 x86_64。
- 除非设置了签名机密（见“构建”），macOS 和 Windows 版本未经公证，也未使用开发者证书签名。
