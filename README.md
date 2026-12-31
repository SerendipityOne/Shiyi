# <img src="src/shiyi/Assets/app.svg" width="40" alt=""> 拾译 · Shiyi

一个为 Linux 桌面设计的轻量中英翻译工具。框选屏幕上的文字，按需翻译或直接复制。也可以选中文字取词，或打开浮窗输入原文。

使用 C 和 GTK 3 开发，常驻后台只负责托盘、快捷键和唤起窗口。项目由 [SerendipityOne](https://github.com/SerendipityOne) 按个人使用需求维护。

## 功能

- 输入或粘贴文本，流式显示译文，支持停止与复制。
- 自动中英互译，也可指定译成简体中文或英文。
- 取词快捷键读取 X11 PRIMARY 选区，不模拟 Ctrl+C、不覆盖 CLIPBOARD。
- 框选截图后在本机执行 Tesseract OCR，可选择翻译或仅复制识别文字。
- 原文“去换行”：直接删除换行符，不补空格、不修改译文、不自动翻译。
- 浮窗在鼠标所在屏幕居中显示，自动聚焦原文框，支持失焦隐藏、置顶、托盘、单实例和登录自启。

```text
拾译 Shiyi                       [置顶] [设置] [关闭]
原文                                  [自动中英互译 ▾]
在此输入或粘贴文字…
[截图翻译] [粘贴] [去换行]                      [翻译]
────────────────────────────────────────────────────
译文    状态                                    [复制]
```

| 操作 | 默认快捷键或入口 |
| --- | --- |
| 打开输入窗口 | Ctrl+Alt+Space |
| 翻译选中文字 | Ctrl+Alt+G |
| 截图 OCR 并翻译 | Ctrl+Alt+O |
| 截图 OCR 并复制（不翻译） | Ctrl+Alt+E |
| 提交 / 停止翻译 | Ctrl+Enter 或翻译 / 停止按钮 |
| 收起浮窗 / 取消截图 | Esc |
| 退出应用 | 托盘 → 退出程序 |

关闭按钮会隐藏浮窗，已发出的翻译可在后台完成，完成后不会自行弹窗。置顶阻止失焦隐藏，Esc 仍可收起。热键可在设置中修改。

浮窗连续隐藏 5 分钟且没有正在进行的操作时，界面进程 `shiyi-ui` 退出。此时只有原生后台 `shiyi-host` 常驻，负责托盘、全局热键和单实例唤起。再次打开时会重新启动界面，恢复原文、译文和翻译状态。当前会话只在内存中保留，托盘退出后清除。

## 适用环境与依赖

当前按个人桌面环境提供：**Ubuntu 24.04、GNOME 46、X11、x86_64、单显示器**。Wayland、多显示器、其他发行版或窗口管理器尚未适配或验证。

运行依赖：

- X11、GTK 3、libsoup 3、GLib 的 TLS 后端（Ubuntu 的 `glib-networking`）和 json-c。
- `xclip`。
- Tesseract，以及 `eng`、`chi_sim`、`chi_tra` 语言数据。
- GNOME 的 GLib/GIO、D-Bus 会话总线和 AppIndicator 扩展，用于单实例和托盘。

源码安装脚本另需 Python 3 和 `desktop-file-validate`。程序不会自动安装系统软件。

OCR 仅面向普通中英文文本，不保证公式、表格或版面结构，也可能混用简繁字形；请核对识别原文。截图时机按当前 GNOME 合成动画处理，其他桌面不在本版兼容承诺内。

## 开始使用

请从源码构建当前版本。构建完成后可以直接运行，也可以安装到应用菜单。请保留整个运行目录，包括 `shiyi` 入口、`shiyi-host`、`shiyi-ui` 和 `Assets`。旧版本的发布包仍采用当时的程序名。

打开“设置”填写自己的 API Key。默认值为：

- 完整接口：`https://api.deepseek.com/chat/completions`
- 模型：`deepseek-v4-flash`
- Chat Completions，`thinking.type=disabled`，`stream=true`

接口、模型和 Key 均可修改。默认模型名来自个人配置，实际可用模型以服务账号为准；可编辑地址不等于支持任意供应商协议。运行包不包含密钥，请勿将密钥提交到仓库或 issue。

## 从源码构建

Ubuntu 24.04 构建需要 `cc`、`pkg-config`、`libglib2.0-dev`、`libx11-dev`、`libgtk-3-dev`、`libsoup-3.0-dev` 和 `libjson-c-dev`。构建脚本使用 GTK 开发依赖中的 `gdk-pixbuf-thumbnailer` 从 SVG 生成标题栏位图。

```bash
git clone https://github.com/SerendipityOne/Shiyi.git
cd Shiyi
bash scripts/build.sh
./.artifacts/linux-x64/shiyi
```

脚本将原生后台和界面编译到 `.artifacts/linux-x64/`。构建目录中已有旧版时，脚本会把原目录移至 `.artifacts/previous-build.*/linux-x64/`。

## 从旧版迁移

从 STranslate Linux 升级时，请先退出旧托盘程序，备份并移走旧的应用菜单和自启文件 `stranslate-linux.desktop`，避免两个程序同时注册快捷键。将原配置 `~/.config/stranslate-linux/settings.json` 迁移至 `~/.config/shiyi/settings.json`，目录权限设为 `0700`、文件权限设为 `0600`。如果目标配置已存在，请保留并核对后再迁移。拾译沿用原接口、密钥、置顶和快捷键设置。安装脚本只负责新安装，不会读取旧密钥。

## 用户级安装、自启与回退

完成源码构建后，在项目根目录运行：

```bash
# 只预览写入范围
python3 scripts/install.py
# 确认后执行首次安装
python3 scripts/install.py --apply
```

默认创建以下目标，支持 `XDG_DATA_HOME` 和 `XDG_CONFIG_HOME`：

- `~/.local/share/shiyi/`：程序。
- `~/.local/share/applications/shiyi.desktop`：应用菜单入口。
- `~/.config/autostart/shiyi.desktop`：默认启用的登录自启。

安装脚本拒绝覆盖已有目标。更新前先退出程序，备份并移走旧程序目录和本应用的两个桌面文件，再重新安装；保留配置目录。回退时退出程序，仅移除上述三个本应用目标，必要时恢复旧备份。

直接运行包可在设置或托盘中开启自启；源码安装默认开启。开关会修改真实启动项，登录使用 `--background`，不弹窗、不自动发送请求。首次配置后请自行重新登录验证。

## 数据和配置

配置位于 `~/.config/shiyi/settings.json`：目录权限 `0700`、文件权限 `0600`。密钥以明文保存在受文件权限保护的配置中，并未加密或接入系统密钥环。

不保存翻译历史。日志仅记录阶段、耗时、HTTP 状态和异常类型，约 1 MiB 后滚动一次。框选时 X11 在本机暂存整屏画面，选区通过管道传给 Tesseract，翻译接口只接收待译文字。

输入或粘贴后需主动提交。取词和截图翻译成功获取文字后直接翻译。没有有效 PRIMARY 时提示手动粘贴，不读取旧剪贴板代替选区。

“截图 OCR 并复制”无需 API Key，识别成功后直接写入 CLIPBOARD，不弹出翻译窗口，也不发送翻译请求。取消或识别失败会保留原剪贴板内容。界面退出后仍可粘贴，直到下一次复制时 `xclip` 交出剪贴板并退出。

错误、截断和缺少完整结束标记不会显示为翻译成功，也不自动重试。停止仅取消客户端读取，不保证服务端停止处理或计费。

## 来源与致谢

原项目：[STranslate](https://github.com/STranslate/STranslate)，采用 MIT 许可证，原版权声明归 zggsong。感谢原作者及贡献者。

本工程参考了上游的翻译协议，参考基线为 [75f616a257bcf34d78d8929152fb579886d1d8e5](https://github.com/STranslate/STranslate/tree/75f616a257bcf34d78d8929152fb579886d1d8e5)。本仓库使用 C 和 GTK 3 实现 Linux 界面、X11 热键、PRIMARY 取词、截图 OCR 和桌面集成。

## 开源许可

本项目采用 **[MIT License](LICENSE)**，保留上游原始版权和许可声明，新增 Linux 实现也以 MIT 发布。使用、修改和再分发时请保留相应版权与许可文本。

“自用”描述项目的维护定位，不附加禁止商用或禁止再分发等限制；具体权利及无担保条款以 MIT 许可证为准。

第三方组件保留各自许可，详见 [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md)。
