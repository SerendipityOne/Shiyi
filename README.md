# <img src="src/shiyi/Assets/app.svg" width="40" alt=""> 拾译 · Shiyi

一个为 Linux 桌面设计的轻量中英翻译工具。框选屏幕上的文字，按需翻译或直接复制。也可以选中文字取词，或打开浮窗输入原文。

使用 C 和 GTK 3 开发，常驻后台只负责托盘、快捷键和唤起窗口。项目由 [SerendipityOne](https://github.com/SerendipityOne) 按个人使用需求维护。

**[下载拾译](https://github.com/SerendipityOne/Shiyi/releases/latest)** · [安装与升级](#安装与升级) · [首次使用](#首次使用)

**v0.8.0** 提供 Ubuntu 24.04、deepin 27、openKylin 3.0 和银河麒麟桌面 V11 的 x86_64 安装包与便携包。自定义 API 新增私有内网 IP 的 HTTP 连接确认。

**统信 UOS V25 专业版待验证**。默认安全策略阻止未签名包安装，本次未提供统信下载包。详见[各系统验收记录](docs/compatibility.md)。

支持 [X11 多显示器混合缩放](#x11-多显示器)。运行 `echo "$XDG_SESSION_TYPE"` 可查看当前会话，无需切换桌面。使用 Wayland 时请先阅读[截图与快捷键说明](#wayland-截图与快捷键)。

## 功能

- 无配置即可离线识别。可添加多个翻译服务，支持自定义流式模型和无需密钥的本地模型。
- 自动中英互译，也可指定译成简体中文或英文。
- 取词读取 PRIMARY 选区，不模拟 Ctrl+C，不用剪贴板旧内容代替选区。Wayland 取词为实验性功能。
- 框选截图后在本机执行 Tesseract OCR，可选择翻译或仅复制识别文字。
- 原文“去换行”：直接删除换行符，不补空格、不修改译文、不自动翻译。
- 浮窗支持失焦隐藏、托盘、单实例和登录自启。X11 下居中显示并支持置顶，Wayland 下由系统决定窗口位置和焦点。

```text
拾译  [自定义 ▾]                   [置顶] [设置] [关闭]
原文  [复制原文]                       [自动中英互译 ▾]
在此输入或粘贴文字…
[截图翻译] [粘贴] [去换行]                      [翻译]
────────────────────────────────────────────────────
译文    状态                                    [复制]
```

| 操作 | X11 默认快捷键或通用入口 |
| --- | --- |
| 打开输入窗口 | Ctrl+Alt+Space |
| 选中取词 | Ctrl+Alt+G |
| 截图识别或翻译 | Ctrl+Alt+O |
| 截图 OCR 并复制（不翻译） | Ctrl+Alt+E |
| 提交 / 停止翻译 | Ctrl+Enter 或翻译 / 停止按钮 |
| 收起浮窗 / 取消截图 | Esc |
| 退出应用 | 托盘 → 退出程序 |

X11 截图时，屏幕会先变暗。按住鼠标左键拖动，框内恢复原色，松开后识别。灰色遮罩和青绿色边框不会进入 OCR。

关闭按钮会隐藏浮窗，已发出的翻译可在后台完成，完成后不会自行弹窗。X11 的「置顶」和 Wayland 的「保持显示」均可阻止失焦隐藏，Esc 仍可收起。

浮窗连续隐藏 5 分钟且没有正在进行的操作时，界面进程 `shiyi-ui` 退出。此时只有原生后台 `shiyi-host` 常驻，负责托盘、全局热键和单实例唤起。再次打开时会重新启动界面，恢复原文、译文和翻译状态。当前会话只在内存中保留，托盘退出后清除。

## X11 多显示器

扩展桌面可以使用不同的分辨率和缩放比例，左右或上下排列。每次只框选一块屏幕，其他屏幕保持正常显示。浮窗跟随系统缩放，空间不足时会缩小到可用区域内。

在 Ubuntu 24.04 GNOME 46 的 X11 虚拟双屏上，已验证一屏 100%、另一屏分别为 125%、150% 和 200% 的组合。其他比例仍可尝试。拾译会核对框选窗口与截图的位置、大小和缩放，发现不一致时会提示并取消本次截图，不识别、不复制、不发送翻译请求。

| 操作 | 选择哪块屏幕 |
| --- | --- |
| 快捷键截图翻译或纯 OCR | 按下快捷键时鼠标所在的屏幕 |
| 点击「截图翻译」或「截图识别」 | 浮窗占据面积最大的屏幕 |
| 打开输入窗口或选中取词 | 按下快捷键时鼠标所在的屏幕 |

截图翻译的浮窗在截图屏居中，识别期间移动鼠标不会改变结果位置。若要截另一屏，按 Esc 取消，把鼠标移到目标屏再按快捷键。

框选时断开屏幕或切换布局会取消本次截图。松开鼠标后识别会继续，原屏消失时结果跟随鼠标所在屏。纯 OCR 成功后仍只复制文字。下次操作会使用新布局。

## Wayland 截图与快捷键

多屏时由桌面管理浮窗位置和焦点。不同屏幕使用不同缩放比例时，支持仍属实验性。

在 GNOME 的截图界面选择区域，按 Enter 确认，Esc 取消。**系统会保存截图并将图片写入剪贴板**，即使 OCR 未识别出文字，原剪贴板内容也可能已被替换。拾译只读取系统返回的文件，保留原图。仅识别时不联网，截图翻译只上传识别出的文字。

**UKUI Wayland** 下，若桌面门户没有实现截图方法，拾译会调用系统的 `grim`，用灰色遮罩显示桌面。拖动框选，松开识别，Esc 取消。图像经内存管道读取，只有选区进入本机 OCR。此流程不保存整屏截图，也不从剪贴板读取图片。系统拒绝授权或用户取消时不会改用其他截图方式。

UKUI 的快捷键设置要求选择应用文件。使用 openKylin 的 `.deb` 时，点击「拾译设置 → 打开系统快捷键设置」，在页面底部添加自定义快捷键，选择程序时搜索 `shiyi`，选择「拾译 · 输入」「拾译 · 取词」「拾译 · 截图」或「拾译 · 仅 OCR」。这些入口不会额外出现在启动菜单里。系统通常已将 Ctrl+Alt+E 分配给文件管理器，可另选 Ctrl+Alt+Y。

**银河麒麟 V11 的 KARE 安装** 使用系统软件源的 `grim`。在拾译设置中复制应用目录，从桌面打开「设置 → 快捷键 → 自定义快捷键 → 添加」。选择程序时双击顶部地址栏，粘贴 `/opt/system/resource/applications` 并回车，搜索 `shiyi` 后选对应入口。系统可能在首次调用翻译服务时询问联网权限，拒绝后仍能离线 OCR。

**GNOME** 下在「拾译设置 → 全局快捷键」中复制命令，点击「打开系统键盘设置」，添加自定义快捷键并粘贴命令。拾译不会改动系统快捷键或已有的 X11 绑定。下表以安装了 `.deb` 为例，便携包请复制实际路径，移动目录后需重新绑定。

| 操作 | 命令 |
| --- | --- |
| 打开输入窗口 | `shiyi --input` 或 `shiyi` |
| 截图识别或翻译 | `shiyi --screenshot` |
| 本机识别并复制 | `shiyi --ocr-copy` |
| 选中取词（实验） | `shiyi --selection` |

纯 OCR 通过临时透明窗口短暂获取焦点，成功后可直接粘贴。若无法取得焦点，会回到原文框，点击「复制原文」即可。取词须先唤起拾译，来源应用不共享选区时请手动粘贴。浮窗取得焦点后再失焦才会收起，「保持显示」不强制窗口位于最前。

## 安装与升级

请在 [v0.8.0 下载页](https://github.com/SerendipityOne/Shiyi/releases/tag/v0.8.0) 选择对应系统的文件。各系统的依赖包名不同，请勿交叉安装。

| 系统 | 安装包 | 便携包 |
| --- | --- | --- |
| Ubuntu 24.04 | `shiyi_0.8.0_amd64.deb` | `Shiyi-linux-x64.tar.gz` |
| deepin 27 | `shiyi-deepin27_0.8.0_amd64.deb` | `Shiyi-linux-x64-deepin27.tar.gz` |
| openKylin 3.0 | `shiyi-openkylin3.0_0.8.0_amd64.deb` | `Shiyi-linux-x64-openkylin3.0.tar.gz` |
| 银河麒麟桌面 V11 | `shiyi-kylinv11_0.8.0_amd64.deb` | `Shiyi-linux-x64-kylinv11.tar.gz` |

### 安装 .deb

将安装包和同名的 `.sha256` 下载到同一目录，先核对 SHA-256。

**银河麒麟桌面 V11 2603** 请双击安装包，在系统安装器中核对来源并按提示操作。若缺少 `grim`，请从银河麒麟官方软件源安装。通过 KARE 安装后可从应用菜单启动，用 `kare -l` 查看。卸载请使用系统提供的应用管理工具。

Ubuntu、deepin 和 openKylin 可使用以下命令。以 Ubuntu 24.04 为例，其他系统请替换文件名。

```bash
sha256sum -c shiyi_0.8.0_amd64.deb.sha256
sudo apt install ./shiyi_0.8.0_amd64.deb
```

在应用菜单打开「拾译」，或在终端运行 `shiyi`。在 Ubuntu 上请确保 GNOME 的 AppIndicator 扩展已启用，以便使用托盘。全新安装默认关闭登录自启，可在托盘或设置中开启。

- **升级**　先从托盘退出程序，再用相同方法安装新版 `.deb`。个人配置和快捷键会保留。
- **卸载**　若已开启登录自启，先在设置中关闭，再从托盘退出，执行 `sudo apt remove shiyi`。个人目录中的配置和密钥会保留。
- **从用户级安装切换**　先关闭旧版自启并退出，备份并移走 `~/.local/share/applications/shiyi.desktop` 和 `~/.local/share/shiyi/`，避免旧的桌面入口优先启动。保留 `~/.config/shiyi/`，在新程序中按需重新开启自启。

### 免安装压缩包

下载对应系统的便携包和校验文件，下面以 Ubuntu 为例。在空目录中校验、解压并运行，保留整个 `linux-x64` 目录。便携包仍需安装运行依赖。

```bash
sha256sum -c Shiyi-linux-x64.tar.gz.sha256
tar -xzf Shiyi-linux-x64.tar.gz
./linux-x64/shiyi
```

### 运行依赖

请核对目标系统的动态库和软件源，勿将 Ubuntu 的安装包直接当作其他系统的原生包。

使用压缩包时请自行安装以下依赖。

- X11、GTK 3、libsecret 1、libsoup 3、GLib 的 TLS 后端（Ubuntu 的 `glib-networking`）和 json-c。
- X11 使用 `xclip`。Wayland 优先使用 `xdg-desktop-portal` 和支持交互式截图的桌面后端，GNOME 使用 `xdg-desktop-portal-gnome`。UKUI 的门户未实现截图时需要 `grim`。
- Tesseract，以及 `eng`、`chi_sim`、`chi_tra` 语言数据。
- GLib/GIO、D-Bus 会话总线和支持 StatusNotifierItem 的托盘。GNOME 可使用 AppIndicator 扩展。系统密钥环需要可用的 Secret Service。

用户级安装脚本另需 Python 3 和 `desktop-file-validate`。

OCR 仅面向普通中英文文本，不保证公式、表格或版面结构，也可能混用简繁字形；请核对识别原文。从浮窗发起截图时已按 GNOME 窗口隐藏动画预留时间，其他桌面仍待验证。

## 首次使用

新装默认进入「仅 OCR」，无需密钥。截图和选中取词只回填原文，点击「复制原文」才复制文字。纯 OCR 复制快捷键始终不翻译。Wayland 桌面可能先把截图写入剪贴板。

打开「设置 → 添加服务」，选择百度翻译、有道翻译、阿里云翻译、火山引擎或自定义 API。各服务独立保存、编辑和删除。可以直接保存，无需先通过测试。「测试连接」向表单里的服务发送固定短句 `Hello`，可能消耗额度，不发送主窗口内容。

标题栏只列出「仅 OCR」和已添加的服务。添加第一个服务时自动选中，删除当前服务后回到「仅 OCR」。切换规则如下。

- **从仅 OCR 切到翻译**　原文留在窗口，点「翻译」或按 Ctrl+Enter 才发送已有文字。
- **从一个引擎切到另一个引擎**　立即将非空原文发送给新引擎重译。处理敏感内容前请先选「仅 OCR」。
- **已选择翻译服务**　之后的截图翻译和选中取词会自动发送新取得的文字。手动输入和粘贴需要主动提交。重新启动只恢复上次选择，不发送原文。
- **回到仅 OCR**　停止读取译文并收起译文区，保留原文和所有已添加的服务。已发出的请求无法撤回。

优先使用系统密钥环。若系统提供密钥服务但未创建默认密钥环，可在保存时点击「创建密钥环…」，在系统窗口中设置密码。重新登录后，系统可能需要你解锁密钥环。密钥环不可用时可取消、选「本地保存」明文写入个人配置，或选「仅本次使用」。临时密钥只在当前托盘会话内传递，界面空闲退出后仍可用。退出托盘后失效，下次重启仍保留服务选择，首次翻译时才提示输入密钥。取消输入不会发送文字。

### 翻译服务

| 服务 | 所需配置 |
| --- | --- |
| [百度翻译](https://fanyi-api.baidu.com/doc/23) | APP ID、密钥 |
| [有道翻译](https://ai.youdao.com/DOCSIRMA/html/trans/api/wbfy/index.html) | 应用 ID、应用密钥 |
| [阿里云翻译](https://help.aliyun.com/zh/machine-translation/developer-reference/api-alimt-2018-10-12-translategeneral) | AccessKey ID、AccessKey Secret |
| [火山引擎](https://www.volcengine.com/docs/4640/65067) | Access Key ID、Secret Access Key |
| 自定义 API | 自定义名称、兼容流式 Chat Completions 的完整接口地址、模型名，可选 API Key |

内置服务使用各自的官方接口，需自行开通并核实费用。自动模式下汉字占字母和汉字总数的一半以上时译成英文，其余译成简体中文。自定义服务以提示词指定方向，支持 HTTPS、本机回环 HTTP 和私有内网 IP 的 HTTP，例如 `http://127.0.0.1:11434/v1/chat/completions`。保存前核对服务主机名。不会跟随重定向或自动改投其他服务。

自定义 API 支持在私有 IPv4（`10.0.0.0/8`、`172.16.0.0/12`、`192.168.0.0/16`）和 IPv6 ULA（`fc00::/7`）地址上使用 HTTP。首次测试连接或保存前需确认明文传输风险，修改地址后重新确认。公网地址和普通域名仍需 HTTPS。

## 从源码构建

Ubuntu 24.04 构建需要 `cc`、`pkg-config`、`libglib2.0-dev`、`libx11-dev`、`libgtk-3-dev`、`libsoup-3.0-dev`、`libsecret-1-dev` 和 `libjson-c-dev`。构建脚本使用 GTK 的 GdkPixbuf 和系统 SVG 加载器（Ubuntu 的 `librsvg2-common`）生成标题栏位图。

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

脚本根据两个可执行文件解析动态库依赖，在 `.artifacts/releases/v0.8.0/` 生成 `.deb`、`.tar.gz` 和各自的 SHA-256 校验文件。请在目标系统中构建。Ubuntu 沿用原文件名，其他系统的文件名带发行版和版本标识（如 `openkylin3.0`、`kylinv11`）。软件包名均为 `shiyi`，升级时请选用对应系统的安装包。

## 从旧版迁移

v0.7.0 移除微软翻译。原微软用户进入「仅 OCR」，原自定义用户沿用原服务和模型，保留快捷键、置顶、方向和自启偏好。旧密钥写入系统密钥环并读回核对后才从配置中移除。密钥环不可用时保留旧明文，稍后再尝试迁移。升级前请备份旧配置，回退旧程序时恢复对应配置。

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

配置位于 `~/.config/shiyi/settings.json`：目录权限 `0700`、文件权限 `0600`。选择本地保存时密钥为明文。请勿分享配置文件。

不保存翻译历史。日志仅记录阶段、耗时、HTTP 状态和异常类型，约 1 MiB 后滚动一次。框选时 X11 在本机暂存目标屏的画面，选区通过管道传给 Tesseract，翻译接口只接收待译文字。

输入或粘贴后需主动提交。翻译模式下取词和截图成功获取文字后直接翻译。没有有效 PRIMARY 时提示手动粘贴，不读取旧剪贴板代替选区。

“截图 OCR 并复制”无需 API Key，不发送翻译请求。X11 下取消或识别失败会保留原剪贴板内容，成功后由 `xclip` 持有文字。Wayland 下复制行为见上方说明。

内置服务返回空结果或无效数据时会提示失败。流式接口出现错误、截断或缺少完整结束标记时不会显示为翻译成功。停止仅取消客户端读取，不保证服务端停止处理或计费。

## 来源与致谢

原项目：[STranslate](https://github.com/STranslate/STranslate)，采用 MIT 许可证，原版权声明归 zggsong。感谢原作者及贡献者。

本工程参考了上游的翻译协议，参考基线为 [75f616a257bcf34d78d8929152fb579886d1d8e5](https://github.com/STranslate/STranslate/tree/75f616a257bcf34d78d8929152fb579886d1d8e5)。本仓库使用 C 和 GTK 3 实现 Linux 界面、X11 热键、PRIMARY 取词、截图 OCR 和桌面集成。

## 开源许可

本项目采用 **[MIT License](LICENSE)**，保留上游原始版权和许可声明，新增 Linux 实现也以 MIT 发布。使用、修改和再分发时请保留相应版权与许可文本。

“自用”描述项目的维护定位，不附加禁止商用或禁止再分发等限制；具体权利及无担保条款以 MIT 许可证为准。

第三方组件保留各自许可，详见 [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md)。
