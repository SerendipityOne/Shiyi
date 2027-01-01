#!/usr/bin/env bash
set -euo pipefail
project_root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$project_root"
src=src/shiyi/native
out=.artifacts/linux-x64
flags=(-std=c11 -O2 -Wall -Wextra -Wno-unused-parameter)
common=("$src/settings.c" "$src/hotkeys.c")
# 旧运行包使用其他程序名，构建时整体备份，防止混入旧入口。
if [[ -d "$out" && ! -x "$out/shiyi" ]]; then
    previous=$(mktemp -d .artifacts/previous-build.XXXXXXXX)
    mv "$out" "$previous/linux-x64"
    printf '旧构建已移至 %s/linux-x64\n' "$previous"
fi
mkdir -p "$out/Assets"
# 后台只链接待机所需的库，GTK 和 HTTP 客户端由界面进程按需加载。
host_flags=$(pkg-config --cflags --libs gio-2.0 x11 json-c)
ui_flags=$(pkg-config --cflags --libs gtk+-3.0 gio-unix-2.0 x11 libsoup-3.0 json-c libsecret-1)
cc "${flags[@]}" "${common[@]}" "$src/host.c" "$src/tray.c" -o "$out/shiyi-host" $host_flags
cc "${flags[@]}" "${common[@]}" "$src/ui.c" "$src/editor.c" "$src/capture.c" \
    "$src/credentials.c" "$src/providers.c" "$src/translation.c" -o "$out/shiyi-ui" $ui_flags
ln -sfn shiyi-host "$out/shiyi"
cp src/shiyi/Assets/{app.svg,shiyi.css} "$out/Assets/"
# 部分桌面不再提供 gdk-pixbuf-thumbnailer，直接使用 GTK 已依赖的 GdkPixbuf。
pixbuf_flags=$(pkg-config --cflags --libs gdk-pixbuf-2.0)
cc "${flags[@]}" scripts/thumbnail.c -o .artifacts/thumbnail $pixbuf_flags
.artifacts/thumbnail "$out/Assets/app.svg" "$out/Assets/shiyi.png"
cp LICENSE THIRD-PARTY-NOTICES.md "$out/"
cp docs/running.md "$out/README.md"
printf '运行包：%s/%s/shiyi\n' "$project_root" "$out"
