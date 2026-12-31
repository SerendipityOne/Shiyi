# STranslate Linux 运行包

这是个人自用和学习用途的非官方 Linux 实现。原项目为 [STranslate/STranslate](https://github.com/STranslate/STranslate)，本项目源码与说明见 [SerendipityOne/STranslate-Linux](https://github.com/SerendipityOne/STranslate-Linux)。保留原作者版权，采用 MIT；“自用”不附加 MIT 以外的使用限制。完整许可见随包 LICENSE、THIRD-PARTY-NOTICES.md 和 licenses 目录。

在解压后的目录中执行：

```bash
./STranslate.Linux
```

不需要另装 .NET。目标为 Ubuntu 24.04 / GNOME 46 / X11 / x86_64 单显示器；仍依赖本机 xclip、ImageMagick、Tesseract 的 eng/chi_sim/chi_tra 数据及正常的 AppIndicator 扩展。其他平台尚未验证。

打开“设置”，在本机填写自己的 API Key。默认完整端点为 `https://api.deepseek.com/chat/completions`，模型为 `deepseek-v4-flash`，可以修改。运行包不包含 Key，不要把密钥提交到公开仓库。

Ctrl+Alt+Space 打开，Ctrl+Alt+G 取词，Ctrl+Alt+O 截图。原文“去换行”直接删除换行符，不插入空格、不自动翻译。Esc 或关闭按钮隐藏浮窗，连续隐藏 5 分钟后释放窗口，再次唤起时恢复原文和译文。通过托盘菜单退出程序。可在设置或托盘启用自启，开启后请保留当前运行目录。

OCR 原图只在本机处理，提取出的文字会发送到配置的翻译接口。配置目录权限 0700、文件权限 0600，密钥不加密；不保存翻译历史。OCR 可能出现简繁字形混用，使用前请核对原文。

源码仓库提供 `scripts/install.py` 完成用户级安装；安装、更新、回退和已知范围详见仓库 README。
