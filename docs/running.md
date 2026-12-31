# STranslate Linux 运行包

这是个人自用和学习用途的非官方 Linux 实现。原项目为 [STranslate/STranslate](https://github.com/STranslate/STranslate)，本项目源码与说明见 [SerendipityOne/STranslate-Linux](https://github.com/SerendipityOne/STranslate-Linux)。完整许可见随包 LICENSE 和 THIRD-PARTY-NOTICES.md。

在解压后的目录中执行：

```bash
./STranslate.Linux
```

目标为 Ubuntu 24.04 / GNOME 46 / X11 / x86_64 单显示器。运行需要系统 GTK 3、GLib/GIO、glib-networking、libsoup 3、json-c、D-Bus 会话总线、AppIndicator 扩展、xclip 和 Tesseract 的 eng/chi_sim/chi_tra 数据。请将 `STranslate.Linux`、`stranslate-host`、`stranslate-ui` 和 `Assets` 保留在同一目录。

使用翻译功能前，请打开“设置”，在本机填写自己的 API Key。默认完整端点为 `https://api.deepseek.com/chat/completions`，模型为 `deepseek-v4-flash`，可以修改。运行包不包含 Key，不要把密钥提交到公开仓库。

默认快捷键为 Ctrl+Alt+Space 打开，Ctrl+Alt+G 取词，Ctrl+Alt+O 截图翻译，Ctrl+Alt+E 截图后仅复制识别文字。可在“设置 → 全局快捷键”中分别修改。原文“去换行”直接删除换行符，不插入空格、不自动翻译。Esc 可取消截图或隐藏浮窗。

连续隐藏 5 分钟且没有正在进行的操作时，界面进程退出，原生后台 `stranslate-host` 继续响应热键和托盘。再次唤起时恢复内存中的原文和译文。托盘退出会结束整个程序并清除会话。可在设置或托盘启用自启，开启后请保留整个运行目录。

OCR 原图只在本机处理。截图翻译会把识别文字发送到配置的翻译接口。仅复制时无需 API Key，识别成功后直接写入剪贴板，不发送请求，也不弹出翻译窗口。配置目录权限 0700、文件权限 0600，密钥不加密，不保存翻译历史。OCR 可能出现简繁字形混用，使用前请核对原文。

源码仓库提供 `scripts/install.py` 完成用户级安装；安装、更新、回退和已知范围详见仓库 README。
