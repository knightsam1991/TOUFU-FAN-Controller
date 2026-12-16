#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""把插件和 Linux 驱动同步到 usb-dist/，供固件打包进虚拟盘。

usb-dist/ 是固件唯一的输入：编译固件时不再读 Windows-plugin/ 和 linux-hwmon/，
所以只拿到 firmware-net/ 一个文件夹也能编译出带安装包的完整固件。

用法：
    python tools/sync-usb-dist.py            # 插件 + 驱动
    python tools/sync-usb-dist.py --windows  # 只同步插件
    python tools/sync-usb-dist.py --linux    # 只同步驱动
    python tools/sync-usb-dist.py --force    # 忽略内容比较，全部重写

插件编译完会自动跑一次（见 plugin 的 .csproj）；驱动改完后在仓库根执行
本脚本，或在 linux-hwmon/ 里执行 make sync。
"""
import argparse
import os
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..'))
DIST = os.path.abspath(os.path.join(HERE, '..', 'usb-dist'))

# (仓库内源文件, usb-dist 下的相对路径)
WINDOWS_FILES = [
    ('Windows-plugin/bin/Release/FanControl.TouFuFanController.dll',
     'windows/FanControl.TouFuFanController.dll'),
]

LINUX_FILES = [
    ('linux-hwmon/toufu_hwmon.c', 'linux/toufu_hwmon.c'),
    ('linux-hwmon/Makefile', 'linux/Makefile'),
    ('linux-hwmon/dkms.conf', 'linux/dkms.conf'),
    ('linux-hwmon/kernel-env.sh', 'linux/kernel-env.sh'),
    ('linux-hwmon/install.sh', 'linux/install.sh'),
    ('linux-hwmon/update.sh', 'linux/update.sh'),
    ('linux-hwmon/uninstall.sh', 'linux/uninstall.sh'),
    ('linux-hwmon/toufu-ldattach', 'linux/toufu-ldattach'),
    ('linux-hwmon/toufu-hwmon@.service', 'linux/toufu-hwmon@.service'),
    ('linux-hwmon/99-toufu-hwmon.rules', 'linux/99-toufu-hwmon.rules'),
    ('linux-hwmon/toufu-hwmon.conf', 'linux/toufu-hwmon.conf'),
    ('linux-hwmon/linux-setup.sh', 'linux/linux-setup.sh'),
]


def same(path_a, path_b):
    try:
        if os.path.getsize(path_a) != os.path.getsize(path_b):
            return False
        with open(path_a, 'rb') as fa, open(path_b, 'rb') as fb:
            return fa.read() == fb.read()
    except OSError:
        return False


def sync_one(src_rel, dst_rel, force):
    src = os.path.join(ROOT, src_rel)
    dst = os.path.join(DIST, dst_rel)
    if not os.path.exists(src):
        print('[skip] %-58s 源文件不存在' % src_rel)
        return 0
    if not force and os.path.exists(dst) and same(src, dst):
        return 0
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copyfile(src, dst)
    if src.endswith(('.sh', 'toufu-ldattach')):
        try:
            os.chmod(dst, 0o755)
        except OSError:
            pass
    print('[sync] %s' % dst_rel)
    return 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--windows', action='store_true', help='只同步 Windows 插件')
    ap.add_argument('--linux', action='store_true', help='只同步 Linux 驱动')
    ap.add_argument('--force', action='store_true', help='忽略内容比较，全部重写')
    args = ap.parse_args()

    do_win = args.windows or not (args.windows or args.linux)
    do_lin = args.linux or not (args.windows or args.linux)

    changed = 0
    if do_win:
        for src, dst in WINDOWS_FILES:
            changed += sync_one(src, dst, args.force)
    if do_lin:
        for src, dst in LINUX_FILES:
            changed += sync_one(src, dst, args.force)

    if changed:
        print('[sync] %d 个文件已更新，重新编译固件即可生效' % changed)
    else:
        print('[sync] 已是最新，无需更新')
    return 0


if __name__ == '__main__':
    sys.exit(main())
