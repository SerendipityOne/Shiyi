# 来源和第三方组件

## 原项目

本项目参考 [STranslate/STranslate](https://github.com/STranslate/STranslate)，基线为 [75f616a257bcf34d78d8929152fb579886d1d8e5](https://github.com/STranslate/STranslate/tree/75f616a257bcf34d78d8929152fb579886d1d8e5)。上游为 MIT，原版权声明 `Copyright © 2022 zggsong zggsong@foxmail.com` 保留在根目录 [LICENSE](LICENSE) 中。新增 Linux 实现同样按 MIT 发布。

## 系统依赖

原生运行包动态链接系统提供的 GLib/GIO、Xlib、GTK 3、GDK、GdkPixbuf、Pango、Cairo、libsoup 3、libsecret 1 和 json-c。HTTPS 使用 GIO 的 TLS 后端。取词和文字识别分别调用系统安装的 xclip 和 Tesseract。

各组件和 OCR 语言数据由系统软件包提供，保留各自的版权和许可。Ubuntu 用户可在对应软件包的 `/usr/share/doc/<包名>/copyright` 中查看许可文本。
