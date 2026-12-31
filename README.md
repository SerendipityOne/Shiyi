# <img src="src/shiyi/Assets/app.svg" width="40" alt=""> 拾译 · Shiyi

一个为 Linux 桌面设计的轻量中英翻译工具。框选屏幕上的文字，按需翻译或直接复制。也可以选中文字取词，或打开浮窗输入原文。

使用 C 和 GTK 3 开发，常驻后台只负责托盘、快捷键和唤起窗口。项目由 [SerendipityOne](https://github.com/SerendipityOne) 按个人使用需求维护。

**[下载拾译](https://github.com/SerendipityOne/Shiyi/releases/latest)** · [安装与升级](#安装与升级) · [首次使用](#首次使用)

适用于 **Ubuntu 24.04 amd64 · GNOME · X11 · 单显示器**。当前不支持 Wayland。先在终端运行 `echo "$XDG_SESSION_TYPE"`，结果应为 `x11`。如果是 Wayland，请保存工作、注销，在登录界面选择用户，点击齿轮并选择“Ubuntu on Xorg”后重新登录。

## 功能

- 新装默认使用免密钥的微软翻译，整段显示译文。也可切换到 DeepSeek 或兼容接口，流式显示译文。两种模式都支持停止与复制。
- 自动中英互译，也可指定译成简体中文或英文。
- 取词快捷键读取 X11 PRIMARY 选区，不模拟 Ctrl+C、不覆盖 CLIPBOARD。
- 框选截图后在本机执行 Tesseract OCR，可选择翻译或仅复制识别文字。
- 原文“去换行”：直接删除换行符，不补空格、不修改译文、不自动翻译。
- 浮窗在鼠标所在屏幕居中显示，自动聚焦原文框，支持失焦隐藏、置顶、托盘、单实例和登录自启。

```text
拾译 Shiyi                       [置顶] [设置] [关闭]
翻译会将文字发送给微软   [试试截图识别] [配置翻译] [×]
原文  [复制原文]                       [自动中英互译 ▾]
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

## 安装与升级

### Ubuntu 安装包（从 v0.3.0 起）

从 [GitHub Releases](https://github.com/SerendipityOne/Shiyi/releases) 下载所选版本的 `.deb` 和同名的 `.sha256` 到同一个目录。以下以 v0.3.0 为例，其他版本请替换文件名。确认校验通过，再用 APT 安装程序及所需依赖。

```bash
sha256sum -c shiyi_0.3.0_amd64.deb.sha256
sudo apt install ./shiyi_0.3.0_amd64.deb
```

在应用菜单打开「拾译」，或在终端运行 `shiyi`。请确保 GNOME 的 AppIndicator 扩展已启用，以便使用托盘。全新安装默认关闭登录自启，可在托盘或设置中开启。

- **升级**　先从托盘退出程序，再用相同方法安装新版 `.deb`。个人配置和快捷键会保留。
- **卸载**　若已开启登录自启，先在设置中关闭，再从托盘退出，执行 `sudo apt remove shiyi`。个人目录中的配置和密钥会保留。
- **从用户级安装切换**　先关闭旧版自启并退出，备份并移走 `~/.local/share/applications/shiyi.desktop` 和 `~/.local/share/shiyi/`，避免旧的桌面入口优先启动。保留 `~/.config/shiyi/`，在新程序中按需重新开启自启。

### 免安装压缩包

也可下载 `Shiyi-linux-x64.tar.gz` 及其 `.sha256`。在空目录中校验、解压并运行，保留整个 `linux-x64` 目录。若所选版本尚未提供 `.deb`，可使用压缩包或从源码构建。

```bash
sha256sum -c Shiyi-linux-x64.tar.gz.sha256
tar -xzf Shiyi-linux-x64.tar.gz
./linux-x64/shiyi
```

### 运行依赖

当前按个人桌面环境提供：**Ubuntu 24.04、GNOME 46、X11、x86_64、单显示器**。Wayland、多显示器、其他发行版或窗口管理器尚未适配或验证。

使用压缩包时请自行安装以下依赖。

- X11、GTK 3、libsoup 3、GLib 的 TLS 后端（Ubuntu 的 `glib-networking`）和 json-c。
- `xclip`。
- Tesseract，以及 `eng`、`chi_sim`、`chi_tra` 语言数据。
- GNOME 的 GLib/GIO、D-Bus 会话总线和 AppIndicator 扩展，用于单实例和托盘。

用户级安装脚本另需 Python 3 和 `desktop-file-validate`。

OCR 仅面向普通中英文文本，不保证公式、表格或版面结构，也可能混用简繁字形；请核对识别原文。截图时机按当前 GNOME 合成动画处理，其他桌面不在本版兼容承诺内。

## 首次使用

新装打开后即可输入文字，按 Ctrl+Enter 翻译。默认使用**微软翻译（免密钥，实验性）**，无需注册 Azure。输入翻译、选中取词和截图翻译都会将待译文字发送给微软。点击引导条右侧的「×」可永久收起微软提示，之后仍可从标题栏「设置」切换服务。

- **试试截图识别**　框选一段文字，松开后回到可编辑的原文框。此过程只在本机运行，点击「复制原文」才会改写剪贴板。取消框选会返回主窗口并保留原文。
- **配置翻译**　在「翻译服务」中选择「微软翻译」或「自定义」，保存后下次翻译生效。已配置密钥的模型服务会收起引导条，缺少密钥时仍会提示配置。

快捷键 `Ctrl+Alt+E` 仍会直接复制识别结果并保持浮窗隐藏，不联网。

### 翻译服务

升级时，已有配置文件的用户继续使用原服务，即使原密钥为空也不会自动改用微软。切换到微软时保留已保存的模型配置，微软请求不会携带模型密钥。请求失败时不会自动重试或转发给其他服务。

**微软翻译**使用 Edge 在线翻译接口（`edge.microsoft.com`），可能限流、变更或停用，没有可承诺的免费额度或可用性。自动中英互译在本机选择目标语言，汉字占字母和汉字总数的一半以上时译成英文，其他情况译成简体中文。混排文本可手动指定方向。

**自定义**需要填写自己的 API Key，预设为 DeepSeek。

- 完整接口：`https://api.deepseek.com/chat/completions`
- 模型：`deepseek-v4-flash`
- Chat Completions，`thinking.type=disabled`，`stream=true`

填写完整接口地址、模型和 API Key 后，点击「测试连接」即可在保存前验证。测试会用当前表单里的参数发送一次固定短句 `Hello`，可能消耗少量额度。收到完整的流式译文才会提示连接成功。测试不会发送主窗口原文、打断翻译或保存设置。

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

### 生成发布文件

在 Ubuntu 24.04 amd64 上另需 Python 3、`dpkg-dev` 和 `desktop-file-utils`。从项目根目录运行，无需管理员权限。

```bash
python3 scripts/package.py
```

脚本会执行原生构建，根据两个可执行文件解析动态库依赖，在 `.artifacts/releases/v0.3.0/` 生成 `.deb`、`.tar.gz` 和各自的 SHA-256 校验文件。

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

默认创建以下两个目标，支持 `XDG_DATA_HOME`。

- `~/.local/share/shiyi/`：程序。
- `~/.local/share/applications/shiyi.desktop`：应用菜单入口。

安装脚本拒绝覆盖已有目标。更新前先从托盘退出程序，备份并移走以上两个目标，再安装新版本。回退时恢复旧备份。配置目录保持不变。

登录自启默认关闭。开启后会在 `~/.config/autostart/shiyi.desktop` 写入带 `--background` 的启动命令。登录时只启动后台，不弹窗、不发送翻译请求。已安装的版本保留已有自启设置。配置和自启路径均支持 `XDG_CONFIG_HOME`。

## 数据和配置

配置位于 `~/.config/shiyi/settings.json`：目录权限 `0700`、文件权限 `0600`。密钥以明文保存在受文件权限保护的配置中，并未加密或接入系统密钥环。

不保存翻译历史。日志仅记录阶段、耗时、HTTP 状态和异常类型，约 1 MiB 后滚动一次。框选时 X11 在本机暂存整屏画面，选区通过管道传给 Tesseract，翻译接口只接收待译文字。

输入或粘贴后需主动提交。取词和截图翻译成功获取文字后直接翻译。没有有效 PRIMARY 时提示手动粘贴，不读取旧剪贴板代替选区。

“截图 OCR 并复制”无需 API Key，识别成功后直接写入 CLIPBOARD，不弹出翻译窗口，也不发送翻译请求。取消或识别失败会保留原剪贴板内容。界面退出后仍可粘贴，直到下一次复制时 `xclip` 交出剪贴板并退出。

微软翻译返回空结果或无效数据时会提示失败。流式接口出现错误、截断或缺少完整结束标记时不会显示为翻译成功。停止仅取消客户端读取，不保证服务端停止处理或计费。

## 来源与致谢

原项目：[STranslate](https://github.com/STranslate/STranslate)，采用 MIT 许可证，原版权声明归 zggsong。感谢原作者及贡献者。

本工程参考了上游的翻译协议，参考基线为 [75f616a257bcf34d78d8929152fb579886d1d8e5](https://github.com/STranslate/STranslate/tree/75f616a257bcf34d78d8929152fb579886d1d8e5)。本仓库使用 C 和 GTK 3 实现 Linux 界面、X11 热键、PRIMARY 取词、截图 OCR 和桌面集成。

## 开源许可

本项目采用 **[MIT License](LICENSE)**，保留上游原始版权和许可声明，新增 Linux 实现也以 MIT 发布。使用、修改和再分发时请保留相应版权与许可文本。

“自用”描述项目的维护定位，不附加禁止商用或禁止再分发等限制；具体权利及无担保条款以 MIT 许可证为准。

第三方组件保留各自许可，详见 [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md)。
