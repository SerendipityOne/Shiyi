#!/usr/bin/env python3
"""预览或执行本应用的用户级首次安装；不覆盖已有安装。"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess

MARKER = '# Managed by STranslate Linux\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--apply', action='store_true', help='执行已确认的安装；默认只预览路径')
    args = parser.parse_args()
    project = Path(__file__).resolve().parent.parent
    source = project / '.artifacts/linux-x64'
    data = Path(os.environ.get('XDG_DATA_HOME', Path.home() / '.local/share'))
    config = Path(os.environ.get('XDG_CONFIG_HOME', Path.home() / '.config'))
    target = data / 'stranslate-linux'
    desktop = data / 'applications/stranslate-linux.desktop'
    autostart = config / 'autostart/stranslate-linux.desktop'
    validate(source, (target, desktop, autostart))
    print(f'程序：{target}\n桌面入口：{desktop}\n默认启用的登录自启：{autostart}')
    print('配置及现有应用不变；登录时仅后台启动，不发送翻译请求。')
    if not args.apply:
        print('尚未安装。确认后添加 --apply 执行。')
        return
    shutil.copytree(source, target)
    executable = desktop_quote(str(target / 'STranslate.Linux'))
    common = MARKER + '[Desktop Entry]\nType=Application\nName=STranslate Linux\nTerminal=false\n'
    desktop.parent.mkdir(parents=True, exist_ok=True)
    desktop.write_text(common + f'Exec={executable}\nIcon={target}/Assets/app.svg\nCategories=Utility;\nStartupWMClass=STranslate.Linux\n', encoding='utf-8')
    autostart.parent.mkdir(parents=True, exist_ok=True)
    autostart.write_text(common + f'Exec={executable} --background\nX-GNOME-Autostart-enabled=true\n', encoding='utf-8')
    subprocess.run(['desktop-file-validate', str(desktop), str(autostart)], check=True)
    print('安装完成。可从应用菜单打开 STranslate Linux。')


def validate(source, destinations):
    """确认运行包包含可执行的启动器和待机后台，再检查桌面依赖与安装目标。"""
    programs = (source / 'STranslate.Linux', source / 'stranslate-host')
    if not all(path.is_file() and os.access(path, os.X_OK) for path in programs) or not (source / 'libhostfxr.so').is_file():
        raise SystemExit('缺少自包含运行包，请先执行 bash scripts/build.sh。')
    for tool in ('xclip', 'import', 'convert', 'tesseract', 'desktop-file-validate'):
        if shutil.which(tool) is None:
            raise SystemExit(f'缺少运行/安装工具：{tool}。请自行安装后重试。')
    languages = subprocess.check_output(['tesseract', '--list-langs'], text=True).splitlines()
    if not {'eng', 'chi_sim', 'chi_tra'}.issubset(languages):
        raise SystemExit('Tesseract 缺少 eng、chi_sim 或 chi_tra 语言数据。')
    for path in destinations:
        if not path.is_absolute() or '\n' in str(path) or '\r' in str(path):
            raise SystemExit('XDG 目录必须是无换行的绝对路径。')
        if path.exists() or path.is_symlink():
            raise SystemExit(f'目标已存在，未覆盖：{path}')


def desktop_quote(path):
    # Exec 先经过 desktop entry 字符串解码，再解析引号；% 是字段代码。
    escaped = ''.join('\\' + c if c in '\\"`$' else c for c in path)
    return '"' + escaped.replace('\\', '\\\\').replace('%', '%%') + '"'


if __name__ == '__main__':
    main()
