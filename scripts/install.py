#!/usr/bin/env python3
"""预览或执行本应用的用户级首次安装；不覆盖已有安装。"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess

MARKER = '# Managed by Shiyi\n'


def main():
    """只安装到当前用户的应用目录，自启交给设置窗口管理。"""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--apply', action='store_true', help='执行已确认的安装；默认只预览路径')
    args = parser.parse_args()
    project = Path(__file__).resolve().parent.parent
    source = project / '.artifacts/linux-x64'
    data = Path(os.environ.get('XDG_DATA_HOME', Path.home() / '.local/share'))
    target = data / 'shiyi'
    desktop = data / 'applications/shiyi.desktop'
    validate(source, (target, desktop))
    print(f'程序：{target}\n桌面入口：{desktop}')
    print('保留已有配置和自启设置。首次安装默认不自启，可从托盘或设置开启。')
    if not args.apply:
        print('尚未安装。确认后添加 --apply 执行。')
        return
    shutil.copytree(source, target, symlinks=True)
    write_desktop(desktop, target / 'shiyi', target / 'Assets/app.svg')
    print('安装完成。可从应用菜单打开拾译。')


def write_desktop(desktop, executable, icon):
    """用户安装和系统包共用菜单标识，系统包用图标主题名。"""
    desktop.parent.mkdir(parents=True, exist_ok=True)
    desktop.write_text(
        MARKER + '[Desktop Entry]\nType=Application\nName=拾译\nTerminal=false\n'
        f'Exec={desktop_quote(str(executable))}\nIcon={icon}\n'
        'Categories=Utility;\nStartupWMClass=Shiyi\nKeywords=Shiyi;翻译;OCR;\n',
        encoding='utf-8')
    subprocess.run(['desktop-file-validate', str(desktop)], check=True)


def validate(source, destinations):
    """确认运行包包含可执行的启动器和待机后台，再检查桌面依赖与安装目标。"""
    programs = (source / 'shiyi', source / 'shiyi-host', source / 'shiyi-ui')
    if not all(path.is_file() and os.access(path, os.X_OK) for path in programs):
        raise SystemExit('原生运行包不完整，请先执行 bash scripts/build.sh。')
    tools = ['tesseract', 'desktop-file-validate']
    if os.environ.get('XDG_SESSION_TYPE') != 'wayland':
        tools.append('xclip')
    for tool in tools:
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
    """Exec 先经过 desktop entry 字符串解码，再解析引号；% 是字段代码。"""
    escaped = ''.join('\\' + c if c in '\\"`$' else c for c in path)
    return '"' + escaped.replace('\\', '\\\\').replace('%', '%%') + '"'


if __name__ == '__main__':
    main()
