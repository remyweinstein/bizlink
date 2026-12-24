# 构建 BizLink

[Русский](building.ru.md) · [English](building.md) · **中文** · [README](../README.zh-CN.md)

如何构建桌面客户端、可移植核心和测试。现成的安装包在 [Releases](../../../releases/latest) 中。

## 桌面客户端

### 构建

需要 CMake、Ninja、Python 3、下一节中的可移植核心依赖，以及包含 Quick、Controls、
Layouts、Shapes、Widgets、Network 和 Test 模块的 Qt 6.4+。三个平台的 CI 脚本见
[portable.yml](../.github/workflows/portable.yml)。

**Apple Silicon 或 Intel 上的 macOS 14+**。安装 Xcode、`pkgconf` 和 Qt 6.8.3。
如果 SDK 不在 `.build/qt` 中，请通过 `QT_ROOT_DIR` 指定其路径。

```sh
scripts/build-deps.sh   # 仅需一次：将依赖库构建到 deps/prefix
scripts/make-app.sh     # .build/desktop/gui/BizLink.app
scripts/make-release.sh # dist/BizLink-<版本>-macos-<arm64 或 x86_64>.zip
```

更新源代码后如果新增了依赖库（最近一个是 FreeRDP），请再次运行
`scripts/build-deps.sh`。

脚本会为运行它的 Mac 的处理器构建程序。发布页面只提供 Apple Silicon 压缩包，因此在
Intel Mac 上 BizLink 会提示新版本，但不会安装：请更新源代码并重新构建。

[发布构建](../.github/workflows/build.yml)为三个系统生成安装包：包含 Qt 和依赖库的 macOS
压缩包（`scripts/make-release.sh`）、包含全部 DLL 以及 Qt 和 GStreamer 插件的 Windows
便携文件夹（`scripts/bundle-windows.py`）、Ubuntu 24.04、Ubuntu 26.04 和 Debian 13 的 `.deb` 软件包
（`scripts/make-deb.sh`，在各系统上分别运行），以及适用于 glibc 2.35 或更高版本的任意 Linux 的
AppImage（`scripts/make-appimage.sh`，在安装该软件包后的 Ubuntu 24.04 上运行）。AppImage 自带 Qt、
GStreamer 和 OpenSSL，因此它们的安全修复只能随新版本发布；图形库和 PipeWire 使用系统自带的
（`scripts/bundle-linux.py`）。与 [`gui/apple/Info.plist`](../gui/apple/Info.plist) 中版本一致的
`vX.Y.Z` 标签会将所有文件发布到 [Releases](../../../releases)。手动运行该 workflow
只会生成构建产物，不会发布。macOS 压缩包默认使用 ad hoc 签名，未经公证。
应用程序标识符为 `ru.sfbmac.BizLink`。

如果仓库设置了 `SIGNPATH_ORGANIZATION_ID` 变量和 `SIGNPATH_API_TOKEN` 机密（有提交权限的
SignPath 用户的令牌），`BizLink.exe` 由 [SignPath](code-signing.md) 签名。`SIGNPATH_PROJECT`
是项目 slug，默认为 `bizlink`。手动运行使用 `test-signing` 策略；标签使用
`SIGNPATH_RELEASE_POLICY` 中的策略，并最多等待 3 小时以便在 SignPath 中批准，未设置该变量时
不签名。SignPath 中的构件配置是
[`.signpath/artifact-configuration.xml`](../.signpath/artifact-configuration.xml) 的副本。

不使用 SignPath 时，如果仓库设置了 `BIZLINK_WIN_SIGN_PFX`（`.pfx` 格式的 Authenticode 证书，base64）和
`BIZLINK_WIN_SIGN_PASSWORD` 机密，`BizLink.exe` 会被签名；否则不签名。本地构建时，
`scripts/sign-windows.sh` 使用相同的变量签名（`BIZLINK_WIN_SIGN_PFX` 为 `.pfx` 的路径），
需要 `osslsigncode`。公司自有 CA 颁发、并通过组策略在电脑上受信任的证书可以在公司内消除
“未知发布者”；SmartScreen 和智能应用控制只信任公共 CA。

在 macOS 上，客户端默认使用 Network.framework 以及原生的通话、文件、视频和 Exchange 模块。
`-DBIZLINK_APPLE_MEDIA=OFF` 会切换到使用 GIO TLS 的基础版本；该版本和命令行客户端的
TLS 设置见下文。

**Ubuntu 24.04、Ubuntu 26.04、Debian 13**。除核心依赖外，还需安装

```sh
sudo apt install clang g++ libblocksruntime-dev libnice-dev libsrtp2-dev libsecret-1-dev \
  freerdp3-dev libportal-dev libxcb-xtest0-dev libxcb-screensaver0-dev libgstreamer-plugins-base1.0-dev gstreamer1.0-pipewire gstreamer1.0-libav \
  gstreamer1.0-plugins-base gstreamer1.0-plugins-good gstreamer1.0-plugins-bad gstreamer1.0-plugins-ugly \
  qt6-base-dev qt6-declarative-dev qt6-svg-dev libgl-dev fonts-dejavu-core \
  qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-layouts \
  qml6-module-qtquick-shapes qml6-module-qtquick-templates qml6-module-qtquick-window \
  qml6-module-qtqml-workerscript
cmake -G Ninja -S . -B .build/desktop -DBIZLINK_GUI=ON -DCMAKE_C_COMPILER=clang \
  -DBIZLINK_GSTREAMER=ON -DBIZLINK_TEST_CODECS=ON
```

在 Wayland 下共享屏幕需要可用的 ScreenCast 门户和 PipeWire；在 X11 下使用 ximagesrc。
空闲检测适用于任何 X11 桌面（Cinnamon、Xfce、MATE、GNOME），在 Wayland 下适用于 GNOME 和 Cinnamon。保存密码需要 Secret Service。

**Windows x64**。在 MSYS2 CLANG64 中安装 CI 中 Windows 任务列出的软件包。
语音、视频和屏幕共享还需要 GStreamer 的 good、bad、ugly 和 libav 插件，
包括 x264enc、avdec_h264 和 d3d11screencapturesrc。

```sh
export OPENSSL_MODULES="$(cygpath -m /clang64/lib/ossl-modules)"
cmake -G Ninja -S . -B .build/desktop -DBIZLINK_GUI=ON -DCMAKE_C_COMPILER=clang -DBIZLINK_GSTREAMER=ON
```

`-DBIZLINK_KERBEROS=OFF` 构建时不包含 Kerberos 登录。其测试需要 `krb5-kdc`、`krb5-admin-server`
和 `krb5-user`（macOS 上为 `brew install krb5`），缺少时会跳过。

`-DBIZLINK_DICTATION=OFF` 构建时不含语音输入。启用时 CMake 会下载 whisper.cpp 源代码（校验 SHA-256）；
离线构建请先解压并设置 `-DFETCHCONTENT_SOURCE_DIR_WHISPER`。在 x86-64 上语音输入需要支持 AVX2 的处理器。
模型是 `speech-models-1` 发布中的文件，可用 `BIZLINK_SPEECH_URL` 指定其他位置。该发布必须标记为 pre-release，
否则更新检查会把它当作新版本。`BizLinkUiTest` 的 `speech` 检查需要 `BIZLINK_TEST_SPEECH`（WAV，16 kHz 单声道）和 `BIZLINK_TEST_MODELS`。

`-DBIZLINK_RDP=OFF` 构建时不使用 FreeRDP，也就没有通过 RDP 的屏幕共享。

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

测试还会检查：以明文 SIP 而非 TLS 应答时拒绝连接、示例 Exchange XML 的处理以及界面场景。
`BIZLINK_TEST_CODECS` 选项会增加使用合成音频和视频的检查。真实设备、企业 Exchange、
经由 Edge 的穿透以及与对方客户端的兼容性需要在目标系统上验证。

## 可移植核心和命令行客户端

CMake 会构建 `bizlink_core` 库、交互式客户端 `sfb-cli` 和诊断工具 `sfb-smoke`，
不依赖 Swift 和 Apple 框架。

### 依赖

- Ubuntu 24.04 — `sudo apt install build-essential cmake ninja-build pkg-config libglib2.0-dev libssl-dev libxml2-dev libkrb5-dev glib-networking python3`。
- macOS — 需要 CMake、Ninja、Python 3 和 pkgconf。运行 `scripts/build-deps.sh` 后，
  在用 CMake 构建前执行 `source scripts/env.sh`。如需 TLS，先运行一次
  `scripts/build-portable-tls.sh`，之后在每个新终端中于项目根目录执行
  `source scripts/portable-env.sh`。它会加载 `.build` 中的 GIO OpenSSL 模块以及
  `/etc/ssl/cert.pem` 中的根证书。可通过 `SSL_CERT_FILE` 指定自己的 PEM 格式受信任根证书。
- Windows — 使用 MSYS2 CLANG64 终端。软件包列表和 `OPENSSL_MODULES` 设置见
  [portable.yml](../.github/workflows/portable.yml)。

### 构建和测试

```sh
cmake -G Ninja -S . -B .build/portable
cmake --build .build/portable
ctest --test-dir .build/portable --output-on-failure
```

测试会在空闲端口上启动本地 SIP 服务器。收到 401 后，服务器检查重发的 REGISTER 中是否带有
NTLM 头，并模拟 200 或 403 应答。另一个测试向客户端发送本地 MESSAGE，并检查文本和
200 OK 确认。本地测试不检查密码和 TLS。`tcp` 模式仅允许用于 127.0.0.1，且始终使用测试密码。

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
    sfb-rdp.c             查看通过 RDP 共享的窗口（FreeRDP）
    sfb-share.c           通过 RDP 显示自己的屏幕（FreeRDP）
Sources/SfbKit/         macOS 上视频、日历和钥匙串的适配层
gui/                    Qt/QML 界面和平台适配层
portable/               可移植的 SIPE 后端和命令行客户端
```

原生 macOS 后端在串行 GCD 队列上运行 SIPE。可移植后端使用 GLib 主循环。
