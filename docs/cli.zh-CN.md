# 命令行客户端 sfb-cli 和 sfb-smoke

[Русский](cli.ru.md) · [English](cli.md) · **中文** · [README](../README.zh-CN.md)

用于 Skype for Business Server 的终端工具。构建方法和 TLS 设置见[构建 BizLink](building.zh-CN.md)。

## 交互式客户端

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

## 使用 sfb-smoke 诊断连接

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
使用 `--kerberos` 时，`sfb-smoke` 和 `sfb-cli` 使用系统的 Kerberos 票据，无需密码。

退出码：0 注册成功，1 初始化错误，2 参数错误，3 连接或注册错误，4 超过 20 秒。

在可移植版本中，请在 GLib 主线程上只使用一个客户端。在事件处理函数之外调用 API，
并保持默认的 `GMainContext` 运行。通话、屏幕共享和文件传输暂不可用。
