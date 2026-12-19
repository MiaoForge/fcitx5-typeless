# fcitx5-typeless

MiaoForge 开发的非官方 Fcitx 5 输入法插件，让 Typeless 在支持的 Linux 应用中通过输入法直接提交听写文字。成功提交时无需借用剪贴板。识别由 Typeless 桌面客户端完成。

An unofficial Fcitx 5 input method for Typeless on Linux. It receives the transcript from the desktop client and commits it to the focused input context. It does not perform speech recognition.

## 听写后立即恢复输入法

从 0.1.1 起，插件在 Fcitx 启动时加载，记住当前输入法组的默认输入法。成功直接上屏后，它会在回复 Typeless 前切回听写前的输入法。比如在英文键盘下听写，结束后仍可打英文，下次切换可直接使用原来的 Rime。无需读取日志或运行额外服务。

直接上屏后，只有同一输入上下文仍有焦点、语音引擎仍激活且原输入法可用时才会恢复。

从 0.1.2 起，空听写、取消听写或剪贴板回退时，只要客户端从语音输入法切回主键盘，插件就会恢复原来的默认输入法，保留当前键盘状态。无需等待或读取日志。客户端若未提交文字也未切换输入法，插件无法判断听写是否结束。更新后请停用已有的外部恢复脚本，避免重复切换。

**从 0.1.0 升级时**，先结束听写并提交正在编辑的拼音。通过托盘退出 Fcitx 5，确认旧进程已退出，再启动 Fcitx 5。直接运行 `fcitx5 -r` 可能让新旧进程同时争用语音套接字，导致插件加载失败。如果已经遇到该问题，请完整退出再启动，并检查当前输入法组中是否仍有 Typeless 语音。

## 兼容范围

已在 Arch 系 Linux x86_64、Hyprland、Fcitx 5.1.25 和 Typeless 2.5.0 下测试。客户端程序路径为 `/opt/Typeless/typeless`。插件不包含 Typeless 客户端、键盘转发工具或桌面快捷键配置。它不能单独解决全局快捷键冲突。

## 从 MiaoForge 安装

按 [arch-repo 安装说明](https://github.com/MiaoForge/arch-repo#installation) 配置签名密钥和仓库后，执行 `sudo pacman -Syu fcitx5-typeless`。已有用户级同名插件时，请先移除旧版，避免它覆盖系统插件。安装后按下方步骤将 Typeless 语音加入输入法组。

## 从源码构建

在 Arch Linux 上需要 `base-devel`、`cmake`、`fcitx5`、`json-c`、`dbus` 和 `python-gobject`。不需要安装 Typeless 即可编译和测试。

```sh
cmake -S . -B build -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBDIR=lib
cmake --build build
ctest --test-dir build --output-on-failure
```

测试会启动独立的 D-Bus 和 Fcitx 进程，使用临时输入法配置。测试模块只接受指定的 Python 解释器，正式模块会拒绝该客户端。只有正式模块有安装规则。

## 本地 Arch 包

```sh
./packaging/arch/build.sh
```

脚本从当前工作树生成源码压缩包和 PKGBUILD，在 `build/arch/` 中运行 makepkg。它不会安装、签名或上传软件包。请先检查本地源码，生成的校验和只用于核对本次打包的归档。

需要安装时，在仓库根目录执行以下命令。已有用户级同名插件时，请先移除旧版，避免用户配置覆盖系统插件。

```sh
sudo pacman -U build/arch/fcitx5-typeless-0.1.2-1-x86_64.pkg.tar.zst
```

1. 结束听写，保存正在编辑的内容，完整退出 Fcitx 5 后重新启动。
2. 在 Fcitx 5 配置中取消“仅显示当前语言”，将 **Typeless Voice / Typeless 语音** 添加到当前输入法组，保留原有键盘布局和默认输入法。
3. 在空白文本框使用 Typeless 听写，检查文字是否只出现一次，以及结束后是否恢复原输入法。客户端可能在直接提交失败时回退到剪贴板。
4. 卸载时先从输入法组移除 Typeless 语音，执行 `sudo pacman -R fcitx5-typeless`，再重启 Fcitx 5。

## 数据与限制

- 插件运行在 Fcitx 进程内，使用 `$XDG_RUNTIME_DIR/typeless-voice-ime/inject.sock`。它会检查连接方的用户 ID 和可执行文件，不区分使用同一程序文件的 Typeless 子进程。
- 听写文字以明文进入内存。插件不记录文字、不读取周围文本、不发起网络连接。Typeless 自身的网络请求、历史记录和剪贴板策略由客户端控制。
- 仅在目标输入上下文仍有焦点且语音引擎已激活时提交。密码和敏感字段保护依赖应用正确设置标志。插件拒绝提交不代表客户端一定不会尝试其他方式。
- 支持 `ping`、`status` 和 `commit`。不支持读取周围文本。客户端协议或安装路径变化后可能需要更新插件。

## 发布流程

推送到 main 和提交拉取请求时自动构建并运行测试。发布时保持 CMake、插件配置和 PKGBUILD.in 中的版本一致，推送对应的稳定版标签（如 `v0.1.2`）。Actions 将测试过的 x86_64 包、源码归档和 PKGBUILD 发布到 GitHub Releases。arch-repo 每小时检查新版本，独立完成签名和分发。

## 许可证

本项目采用 [GNU 通用公共许可证第 3 版](LICENSE)，仅限第 3 版（`GPL-3.0-only`）。此授权不涵盖 Typeless 桌面客户端。
