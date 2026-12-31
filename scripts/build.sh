#!/usr/bin/env bash
set -euo pipefail
project_root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$project_root"
src=src/STranslate.Linux/native
out=.artifacts/linux-x64
flags=(-std=c11 -O2 -Wall -Wextra -Wno-unused-parameter)
common=("$src/settings.c" "$src/hotkeys.c")
# 旧自包含构建含整套 .NET 库，移到独立目录以免混入原生运行包。
if [[ -f "$out/libhostfxr.so" ]]; then
    previous=$(mktemp -d .artifacts/previous-build.XXXXXXXX)
    mv "$out" "$previous/linux-x64"
    printf '旧构建已移至 %s/linux-x64\n' "$previous"
fi
mkdir -p "$out/Assets"
# 后台只链接待机所需的库，GTK 和 HTTP 客户端由界面进程按需加载。
host_flags=$(pkg-config --cflags --libs gio-2.0 x11 json-c)
ui_flags=$(pkg-config --cflags --libs gtk+-3.0 gio-unix-2.0 x11 libsoup-3.0 json-c)
cc "${flags[@]}" "${common[@]}" "$src/host.c" "$src/tray.c" -o "$out/stranslate-host" $host_flags
cc "${flags[@]}" "${common[@]}" "$src/ui.c" "$src/editor.c" "$src/capture.c" \
    "$src/translation.c" -o "$out/stranslate-ui" $ui_flags
ln -sfn stranslate-host "$out/STranslate.Linux"
cp src/STranslate.Linux/Assets/app.svg "$out/Assets/"
cp LICENSE THIRD-PARTY-NOTICES.md "$out/"
cp docs/running.md "$out/README.md"
printf '运行包：%s/%s/STranslate.Linux\n' "$project_root" "$out"
