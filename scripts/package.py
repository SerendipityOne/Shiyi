#!/usr/bin/env python3
"""从同一次原生构建生成本机 amd64 安装包、便携包和校验文件。"""
from pathlib import Path
import os
import platform
import shutil
import subprocess
import tempfile

from install import write_desktop

VERSION = '0.8.0'
PROJECT = Path(__file__).resolve().parent.parent
RELEASE = PROJECT / '.artifacts/releases' / f'v{VERSION}'
# 各发行版的动态库包名不同，合并发布附件时不能覆盖同版本的其他构建。
SYSTEM = platform.freedesktop_os_release()
DISTRO = SYSTEM['ID']
SUFFIX = f"-{DISTRO}{SYSTEM['VERSION_ID']}" if DISTRO in ('deepin', 'openkylin', 'kylin', 'uos') else ''


def main():
    """只在临时目录组装归档，不接触已安装的程序及用户配置。"""
    if subprocess.check_output(['dpkg', '--print-architecture'], text=True).strip() != 'amd64':
        raise SystemExit('当前仅支持在 amd64 系统上打包。')
    os.umask(0o022)
    subprocess.run(['bash', 'scripts/build.sh'], cwd=PROJECT, check=True)
    RELEASE.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=RELEASE) as temp:
        work = Path(temp)
        bundle = stage_bundle(work)
        archive = RELEASE / f'Shiyi-linux-x64{SUFFIX}.tar.gz'
        subprocess.run(['tar', '--sort=name', '--owner=0', '--group=0', '--numeric-owner',
                        '-czf', archive, '-C', work, bundle.name], check=True)
        deb = build_deb(work, bundle)
    for package in (archive, deb):
        checksum = subprocess.check_output(['sha256sum', package.name], cwd=RELEASE)
        (RELEASE / (package.name + '.sha256')).write_bytes(checksum)
    print(f'发布文件已生成在 {RELEASE}')


def stage_bundle(work):
    """按清单取文件，避免构建目录中残留的其他内容进入发布包。"""
    source = PROJECT / '.artifacts/linux-x64'
    bundle = work / 'linux-x64'
    (bundle / 'Assets').mkdir(parents=True)
    for name in ('shiyi-host', 'shiyi-ui', 'Assets/app.svg', 'Assets/shiyi.png',
                 'Assets/shiyi.css', 'LICENSE', 'THIRD-PARTY-NOTICES.md', 'README.md'):
        shutil.copyfile(source / name, bundle / name)
    for name in ('shiyi-host', 'shiyi-ui'):
        (bundle / name).chmod(0o755)
    (bundle / 'shiyi').symlink_to('shiyi-host')
    return bundle


def build_deb(work, bundle):
    """入口按 /proc/self/exe 找同目录的界面和资源，包管理器只管理系统路径。"""
    root = work / 'package'
    app = root / 'usr/lib/shiyi'
    app.parent.mkdir(parents=True)
    bundle.rename(app)
    (root / 'usr/bin').mkdir()
    (root / 'usr/bin/shiyi').symlink_to('../lib/shiyi/shiyi')
    share = root / 'usr/share'
    icons = share / 'icons/hicolor/scalable/apps'
    icons.mkdir(parents=True)
    shutil.copyfile(app / 'Assets/app.svg', icons / 'shiyi.svg')
    write_desktop(share / 'applications/shiyi.desktop', '/usr/bin/shiyi', 'shiyi')
    if DISTRO in ('openkylin', 'kylin'):
        write_ukui_shortcuts(share / 'applications')
    docs = share / 'doc/shiyi'
    docs.mkdir(parents=True)
    (app / 'LICENSE').rename(docs / 'copyright')
    for name in ('THIRD-PARTY-NOTICES.md', 'README.md'):
        (app / name).rename(docs / name)

    # 自动提取两个程序直接链接的库，另列出外部工具、语言包和动态加载的后端。
    (root / 'DEBIAN').mkdir()
    (work / 'debian').mkdir()
    (work / 'debian/control').write_text('Source: shiyi\n\nPackage: shiyi\nArchitecture: amd64\n')
    deps = subprocess.check_output(['dpkg-shlibdeps', '-O', app / 'shiyi-host', app / 'shiyi-ui'],
                                   cwd=work, text=True).strip().removeprefix('shlibs:Depends=')
    # 银河麒麟 V11 的默认 Wayland 会话没有截图门户，也未预装 grim，剪贴板由 GTK 处理。
    deps += ', grim' if DISTRO == 'kylin' else ', xclip'
    optional = {'ubuntu': 'gnome-shell-extension-appindicator', 'openkylin': 'grim'}
    recommends = f'Recommends: {optional[DISTRO]}\n' if DISTRO in optional else ''
    (root / 'DEBIAN/control').write_text(f"""Package: shiyi
Version: {VERSION}
Architecture: amd64
Section: utils
Priority: optional
Maintainer: SerendipityOne <100694282+SerendipityOne@users.noreply.github.com>
Homepage: https://github.com/SerendipityOne/Shiyi
Depends: {deps}, glib-networking, librsvg2-common, tesseract-ocr,
 tesseract-ocr-eng, tesseract-ocr-chi-sim, tesseract-ocr-chi-tra
{recommends}Description: 拾译 · 轻量中英翻译和本地截图文字识别
 支持选中取词、截图翻译和离线 OCR。支持多个翻译服务和系统密钥环。
 X11 支持多屏混合缩放。Wayland 需手动绑定快捷键，UKUI 可用 grim 截图。
""", encoding='utf-8')
    deb = RELEASE / f'shiyi{SUFFIX}_{VERSION}_amd64.deb'
    subprocess.run(['dpkg-deb', '--root-owner-group', '--build', root, deb], check=True)
    return deb


def write_ukui_shortcuts(directory):
    """UKUI 要求选择应用文件，NoDisplay 避免应用菜单出现四个额外图标。"""
    for action, name in (('input', '输入'), ('selection', '取词'),
                         ('screenshot', '截图'), ('ocr-copy', '仅 OCR')):
        entry = directory / f'shiyi-{action}.desktop'
        entry.write_text(
            f'[Desktop Entry]\nType=Application\nName=拾译 · {name}\nIcon=shiyi\n'
            f'Exec=/usr/bin/shiyi --{action}\nTerminal=false\nNoDisplay=true\n',
            encoding='utf-8')
        subprocess.run(['desktop-file-validate', entry], check=True)


if __name__ == '__main__':
    main()
