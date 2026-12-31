# STranslate Linux

参考 [STranslate/STranslate](https://github.com/STranslate/STranslate) 的 **非官方 Linux 自用实现**，面向 Ubuntu / GNOME / X11 桌面的中英翻译。

本项目由 [SerendipityOne](https://github.com/SerendipityOne) 按个人使用需求维护并开源，主要用于自用和学习，不承诺持续维护、功能完整性或适配所有 Linux 桌面。

## 来源与致谢

原项目：[STranslate](https://github.com/STranslate/STranslate)，采用 MIT 许可证，原版权声明归 zggsong。感谢原作者及贡献者。

本工程参考了上游的翻译协议和 MVVM 实践，参考基线为 [75f616a257bcf34d78d8929152fb579886d1d8e5](https://github.com/STranslate/STranslate/tree/75f616a257bcf34d78d8929152fb579886d1d8e5)。Linux 界面、X11 热键、PRIMARY 取词、截图 OCR 和桌面集成在本仓库实现；此版本不代表上游官方发布，也不提供上游 WPF 插件兼容性。

## 功能

- 输入或粘贴文本，流式显示译文，支持停止与复制。
- 自动中英互译，也可指定译成简体中文或英文。
- 全局快捷键读取 X11 PRIMARY 选区，不模拟 Ctrl+C、不覆盖 CLIPBOARD。
- 框选截图后在本机执行 Tesseract OCR，再翻译识别文字。
- 原文“去换行”：直接删除换行符，不补空格、不修改译文、不自动翻译。
- 鼠标附近浮窗、失焦隐藏、置顶、托盘、单实例和登录自启。

```text
STranslate                         [置顶] [设置]
翻译方向：[自动中英互译 / 中文 / 英文]
原文
[粘贴] [去换行] [截图 OCR]              [翻译]
译文
状态                                [复制译文]
```

| 操作 | 默认快捷键或入口 |
| --- | --- |
| 打开输入窗口 | Ctrl+Alt+Space |
| 翻译选中文字 | Ctrl+Alt+G |
| 框选截图 OCR | Ctrl+Alt+O |
| 提交 / 停止翻译 | Ctrl+Enter 或翻译 / 停止按钮 |
| 收起浮窗 / 取消截图 | Esc |
| 退出应用 | 托盘 → 退出程序 |

关闭按钮会隐藏浮窗，已发出的翻译可在后台完成，完成后不会自行弹窗。置顶阻止失焦隐藏，Esc 仍可收起。热键可在设置中修改。

浮窗连续隐藏 5 分钟且没有正在进行的操作时，界面进程退出。此时只有原生后台 `stranslate-host` 常驻，负责托盘、全局热键和单实例唤起。再次打开时会重新启动界面，恢复原文、译文和翻译状态。当前会话只在内存中保留，托盘退出后清除。

## 适用环境与依赖

当前按个人桌面环境提供：**Ubuntu 24.04、GNOME 46、X11、x86_64、单显示器**。Wayland、多显示器、其他发行版或窗口管理器尚未适配或验证。

运行依赖：

- 常见 Linux 桌面图形库，包括 X11、Fontconfig 等 Avalonia 运行依赖。
- `xclip`。
- ImageMagick 的 `import` 和 `convert`。
- Tesseract，以及 `eng`、`chi_sim`、`chi_tra` 语言数据。
- GNOME 的 GLib/GIO、D-Bus 会话总线和 AppIndicator 扩展，用于单实例和托盘。

源码安装脚本另需 Python 3 和 `desktop-file-validate`。程序不会自动安装系统软件。

OCR 仅面向普通中英文文本，不保证公式、表格或版面结构，也可能混用简繁字形；请核对识别原文。截图时机按当前 GNOME 合成动画处理，其他桌面不在本版兼容承诺内。

## 下载运行包

从 [GitHub Releases](https://github.com/SerendipityOne/STranslate-Linux/releases) 下载 `STranslate-linux-x64.tar.gz` 和同名 `.sha256` 校验文件。首次发布标记为预发布版本。

在下载目录中执行：

```bash
sha256sum -c STranslate-linux-x64.tar.gz.sha256
tar -xzf STranslate-linux-x64.tar.gz
./linux-x64/STranslate.Linux
```

运行包自带 .NET 运行时，不需要另装全局 .NET。请保留整个解压目录；若从这里启用登录自启，请将它放在长期保留的位置。

打开“设置”填写自己的 API Key。默认值为：

- 完整接口：`https://api.deepseek.com/chat/completions`
- 模型：`deepseek-v4-flash`
- Chat Completions，`thinking.type=disabled`，`stream=true`

接口、模型和 Key 均可修改。默认模型名来自个人配置，实际可用模型以服务账号为准；可编辑地址不等于支持任意供应商协议。运行包不包含密钥，请勿将密钥提交到仓库或 issue。

## 从源码构建

准备 [Microsoft .NET SDK](https://dotnet.microsoft.com/download/dotnet/10.0) **10.0.403**，版本由 `global.json` 固定。当前依赖为 Avalonia 11.3.22、CommunityToolkit.Mvvm 8.4.2，NuGet 依赖使用锁文件。

构建时会一并编译原生后台。Ubuntu 24.04 需要 `cc`、`pkg-config`、`libglib2.0-dev` 和 `libx11-dev`。

```bash
git clone https://github.com/SerendipityOne/STranslate-Linux.git
cd STranslate-Linux
bash scripts/build.sh
./.artifacts/linux-x64/STranslate.Linux
```

脚本优先使用可选的 `work/dotnet` SDK，否则调用系统 PATH 中的匹配 SDK。NuGet 缓存位于 `work/nuget`，自包含产物位于 `.artifacts/linux-x64/`；这些构建产物不进入 Git。

## 用户级安装、自启与回退

完成源码构建后，在项目根目录运行：

```bash
# 只预览写入范围
python3 scripts/install.py
# 确认后执行首次安装
python3 scripts/install.py --apply
```

默认创建以下目标，支持 `XDG_DATA_HOME` 和 `XDG_CONFIG_HOME`：

- `~/.local/share/stranslate-linux/`：程序。
- `~/.local/share/applications/stranslate-linux.desktop`：应用菜单入口。
- `~/.config/autostart/stranslate-linux.desktop`：默认启用的登录自启。

安装脚本拒绝覆盖已有目标。更新前先退出程序，备份并移走旧程序目录和本应用的两个桌面文件，再重新安装；保留配置目录。回退时退出程序，仅移除上述三个本应用目标，必要时恢复旧备份。

直接运行包可在设置或托盘中开启自启；源码安装默认开启。开关会修改真实启动项，登录使用 `--background`，不弹窗、不自动发送请求。首次配置后请自行重新登录验证。

## 数据和配置

配置位于 `~/.config/stranslate-linux/settings.json`：目录权限 `0700`、文件权限 `0600`。密钥以明文保存在受文件权限保护的配置中，并未加密或接入系统密钥环。

不保存翻译历史。日志仅记录阶段、耗时、HTTP 状态和异常类型，约 1 MiB 后滚动一次。截图和裁片仅在本机临时处理，结束后清理；翻译会把待译文字发送到设置中的接口，不上传图片。

输入或粘贴后需主动提交；取词和 OCR 成功后直接翻译。只有“复制译文”主动写入 CLIPBOARD。没有有效 PRIMARY 时提示手动粘贴，不读取旧剪贴板代替选区。

错误、截断和缺少完整结束标记不会显示为翻译成功，也不自动重试。停止仅取消客户端读取，不保证服务端停止处理或计费。

## 开源许可

本项目采用 **[MIT License](LICENSE)**，保留上游原始版权和许可声明，新增 Linux 实现也以 MIT 发布。使用、修改和再分发时请保留相应版权与许可文本。

“自用”描述项目的维护定位，不附加禁止商用或禁止再分发等限制；具体权利及无担保条款以 MIT 许可证为准。

第三方组件保留各自许可，详见 [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md)。运行包附带 .NET、Avalonia、CommunityToolkit、SkiaSharp、HarfBuzzSharp、MicroCom 和 Tmds.DBus 的相关许可文本。
