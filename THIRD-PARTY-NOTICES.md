# 来源和第三方组件

## 原项目

本项目参考 [STranslate/STranslate](https://github.com/STranslate/STranslate)，基线为 [75f616a257bcf34d78d8929152fb579886d1d8e5](https://github.com/STranslate/STranslate/tree/75f616a257bcf34d78d8929152fb579886d1d8e5)。上游为 MIT，原版权声明 `Copyright © 2022 zggsong zggsong@foxmail.com` 保留在根目录 [LICENSE](LICENSE) 中。新增 Linux 实现同样按 MIT 发布。

## 运行依赖

| 组件 | 版本 | 来源 | 许可 |
| --- | --- | --- | --- |
| .NET runtime | 10.0.14 | [dotnet/runtime](https://github.com/dotnet/runtime) | MIT 及第三方许可 |
| Avalonia 及其桌面组件 | 11.3.22 | [AvaloniaUI/Avalonia](https://github.com/AvaloniaUI/Avalonia) | MIT |
| CommunityToolkit.Mvvm | 8.4.2 | [CommunityToolkit/dotnet](https://github.com/CommunityToolkit/dotnet) | MIT |
| SkiaSharp / Linux NativeAssets | 2.88.9 | [mono/SkiaSharp](https://github.com/mono/SkiaSharp) | MIT 及其原生依赖许可 |
| HarfBuzzSharp / Linux NativeAssets | 8.3.1.1 | [mono/SkiaSharp](https://github.com/mono/SkiaSharp) | MIT 及其原生依赖许可 |
| MicroCom.Runtime | 0.11.0 | [kekekeks/MicroCom](https://github.com/kekekeks/MicroCom) | MIT |
| Tmds.DBus.Protocol | 0.21.3 | [tmds/Tmds.DBus](https://github.com/tmds/Tmds.DBus) | MIT |

完整依赖版本和包校验摘要见 `src/STranslate.Linux/packages.lock.json`。Avalonia.BuildServices 等构建依赖不作为独立运行服务使用。

## 运行包中的许可文本

构建脚本从对应版本的 NuGet 包复制许可和第三方声明，并加入仓库中保留的文本：

- `LICENSE`：上游和本项目的 MIT 声明。
- `DOTNET-LICENSE.TXT`、`DOTNET-THIRD-PARTY-NOTICES.TXT`。
- `licenses/avalonia.txt`。
- `licenses/communitytoolkit.md`。
- `licenses/skiasharp.txt`、`licenses/skiasharp-notices.txt`。
- `licenses/harfbuzzsharp.txt`、`licenses/harfbuzzsharp-notices.txt`。
- `licenses/microcom.txt`、`licenses/tmds-dbus.txt`。

上面路径以解压后的运行包目录为基准。源码仓库的 `licenses/` 保留 Avalonia、MicroCom 和 Tmds.DBus 许可，其余文本在构建时从锁定的依赖包取得。Tmds.DBus 文本对应提交 `8cb04f66c330b64244e996ff68f685f27f7381a0`。

原生后台动态链接系统的 Xlib 和 GLib/GIO。它们与 ImageMagick、Tesseract、xclip 和桌面图形库均使用系统已安装副本，适用各自的许可。
