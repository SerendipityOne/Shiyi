# 拾译 · Shiyi

拾译是一个面向 Linux 桌面的中英翻译与截图文字识别工具。源码与说明见 [SerendipityOne/Shiyi](https://github.com/SerendipityOne/Shiyi)。项目来源与许可见随包 LICENSE 和 THIRD-PARTY-NOTICES.md。

使用 Ubuntu 安装包的用户可从应用菜单打开「拾译」，或运行 `shiyi`。使用压缩包的用户请在解压后的目录中执行以下命令。

```bash
./shiyi
```

目标为 Ubuntu 24.04 / GNOME 46 / x86_64 单显示器，支持 X11 和 Wayland。运行需要系统 GTK 3、GLib/GIO、glib-networking、libsoup 3、json-c、D-Bus 会话总线、AppIndicator 扩展和 Tesseract 的 eng/chi_sim/chi_tra 数据。X11 使用 xclip，Wayland 截图使用 GNOME 自带的 xdg-desktop-portal 与 xdg-desktop-portal-gnome。使用压缩包时请将 `shiyi`、`shiyi-host`、`shiyi-ui` 和 `Assets` 保留在同一目录。

Wayland 下在系统截图界面框选后按 Enter 确认，Esc 取消。GNOME 会保存截图并将图片写入剪贴板，拾译保留系统生成的文件。纯 OCR 会尝试直接复制文字，无法获取焦点时请在浮窗中点「复制原文」。浮窗位置和激活由桌面决定。「保持显示」仅关闭失焦隐藏。

首次打开时，点「试试截图识别」即可在本机识别文字，无需联网或填写密钥。识别结果回到原文框，可先编辑再点「复制原文」。取消框选会保留原文。

新装默认使用微软翻译（免密钥，实验性），输入文字后按 Ctrl+Enter 即可翻译。翻译时会把待译文字发送给微软 Edge 在线翻译服务，整段返回译文。自动模式下汉字占多数时译成英文，其他情况译成简体中文，也可手动指定方向。点击「×」后不再显示微软引导。服务可能限流、变更或停用，失败时不会自动切换服务。

点「配置翻译」或标题栏「设置」即可切换翻译服务。已有配置升级后沿用原服务。「自定义」支持流式翻译，需要填写自己的 API Key，预设接口为 `https://api.deepseek.com/chat/completions`，模型为 `deepseek-v4-flash`。切回微软会保留已保存的模型配置，不会将密钥发送给微软。

自定义服务可在保存前点「测试连接」。测试使用当前填写的地址、模型和密钥发送固定短句 `Hello`，可能消耗少量额度。测试不会发送主窗口原文，也不会自动保存配置。

X11 默认快捷键为 Ctrl+Alt+Space 打开，Ctrl+Alt+G 取词，Ctrl+Alt+O 截图翻译，Ctrl+Alt+E 截图后仅复制识别文字。可在“设置 → 全局快捷键”中分别修改。原文“去换行”直接删除换行符，不插入空格、不自动翻译。Esc 可取消截图或隐藏浮窗。

Wayland 下在拾译的「设置 → 全局快捷键」中复制命令，打开系统键盘设置并添加自定义快捷键。四项命令分别是 `shiyi --input`、`shiyi --selection`、`shiyi --screenshot`、`shiyi --ocr-copy`。便携包请使用实际路径。取词为实验性功能，唤起后若无法读取选区，请手动粘贴。拾译不会自动翻译旧剪贴板内容。

连续隐藏 5 分钟且没有正在进行的操作时，界面进程退出，原生后台 `shiyi-host` 继续响应热键和托盘。再次唤起时恢复内存中的原文和译文。托盘退出会结束整个程序并清除会话。新安装默认关闭登录自启。可在设置或托盘开启，使用便携包时请保留整个运行目录。

OCR 原图只在本机处理。截图翻译会把识别文字发送到配置的翻译接口。配置目录权限 0700、文件权限 0600，密钥不加密，不保存翻译历史。OCR 可能出现简繁字形混用，使用前请核对原文。

使用 Ubuntu 安装包时，先退出拾译，再用 APT 安装新版 `.deb`。卸载前请关闭自启并退出程序，然后执行 `sudo apt remove shiyi`。卸载保留个人配置及密钥。

源码仓库提供 `scripts/install.py` 完成用户级安装；安装、更新、回退和已知范围详见仓库 README。
