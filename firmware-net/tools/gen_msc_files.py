#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""把 usb-dist/ 里的内容打包进固件，供虚拟 U 盘和网页下载使用。

用法（构建时由 CMake 自动调用，也可手动执行）：
    python tools/gen_msc_files.py [--out build/msc_files.h]

usb-dist/ 是虚拟盘内容的唯一来源，按文件夹对应盘上的目录：
    usb-dist/windows/  -> Windows插件
    usb-dist/linux/    -> Linux驱动
    usb-dist/root/     -> 根目录的现场生成文件模板（*.in，仅作固件数据，不上盘）

产物 msc_files.h：
  · MSC_PACK[]     —— 虚拟盘上的每个文件（名字 UTF-16 + 所属文件夹 + 内容）
  · MSC_BUNDLE[]   —— 同样内容的 zip，网页「下载安装包」直接下发
  · MSC_TPL_*      —— 根目录控制页与说明的模板，运行时替换 {{IP}} / {{HOST}}

虚拟盘是只读 FAT16，内容全部放在 Flash 里（XIP），不占 RAM。
usb-dist/ 里的插件和驱动由 tools/sync-usb-dist.py 从各自的工程目录同步过来；
只拿 firmware-net 这一个文件夹也能编译出完整固件。
"""
import argparse
import io
import os
import re
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
DIST = os.path.join(HERE, '..', 'usb-dist')
ROOT = os.path.join(DIST, 'root')

# 根目录现场生成文件：模板文件名、生成到固件里的宏前缀、盘上文件名
TEMPLATES = [
    ('打开控制页.html.in',        'MSC_TPL_PAGE_ZH',   '打开控制页.html'),
    ('Open-Control-Page.html.in', 'MSC_TPL_PAGE_EN',   'Open-Control-Page.html'),
    ('使用说明.txt.in',           'MSC_TPL_README_ZH', '使用说明.txt'),
    ('README-EN.txt.in',          'MSC_TPL_README_EN', 'README-EN.txt'),
]

# 占位符可替换内容的最大长度：IP 最长 15（255.255.255.255），主机名缓冲 24（usbnet.c）
PH_MAX_LEN = {'IP': 15, 'HOST': 23}
PH_RE = re.compile(rb'\{\{([^{}]*)\}\}')

# 虚拟盘上的文件夹：目录号 + 显示名，键是 usb-dist 下的子目录名
FOLDERS = [
    ('windows', 0, 'Windows插件'),
    ('linux', 1, 'Linux驱动'),
]
FOLDER_NAME = {dir_id: label for _sub, dir_id, label in FOLDERS}

# 纯中文名推不出合法 8.3 短名，必须显式给（不含点，11 字节）
SHORT_NAME = {
    '使用说明.txt': 'SHIYON~1TXT',
    'README-EN.txt': 'README~1TXT',
}

SKIP_NAMES = {'thumbs.db', 'desktop.ini', '.gitkeep', '.gitignore'}
SKIP_SUFFIX = ('.tmp', '.bak', '.swp')

BUNDLE_NAME = 'TOUFU-FAN-1.0.zip'
BUNDLE_ROOT = 'TOUFU-FAN'


def utf16_units(text):
    raw = text.encode('utf-16-le')
    return [raw[i] | (raw[i + 1] << 8) for i in range(0, len(raw), 2)]


def hex_array(name, data, indent='    '):
    if not data:
        return 'static const uint8_t %s[1] = { 0 };\n' % name
    out = ['static const uint8_t %s[%d] = {\n' % (name, len(data))]
    line = []
    for i, b in enumerate(data):
        line.append('0x%02X' % b)
        if len(line) == 16:
            out.append(indent + ','.join(line) + ',\n')
            line = []
    if line:
        out.append(indent + ','.join(line) + ',\n')
    out.append('};\n')
    return ''.join(out)


def u16_array(name, units, indent='    '):
    out = ['static const uint16_t %s[%d] = {\n' % (name, len(units))]
    line = []
    for u in units:
        line.append('0x%04X' % u)
        if len(line) == 12:
            out.append(indent + ','.join(line) + ',\n')
            line = []
    if line:
        out.append(indent + ','.join(line) + ',\n')
    out.append('};\n')
    return ''.join(out)


def build_bundle(items):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for disk_name, data, folder, _sfn in items:
            info = zipfile.ZipInfo('%s/%s/%s' % (BUNDLE_ROOT, FOLDER_NAME[folder], disk_name))
            info.date_time = (2026, 1, 1, 0, 0, 0)
            info.external_attr = (0o755 if disk_name.endswith(('.sh', 'toufu-ldattach')) else 0o644) << 16
            info.compress_type = zipfile.ZIP_DEFLATED
            zf.writestr(info, data)
    return buf.getvalue()


def read_payload(path):
    with open(path, 'rb') as f:
        data = f.read()
    if path.lower().endswith(('.txt', '.txt.in')):
        # 记事本靠 BOM 认 UTF-8；行尾统一 CRLF，源文件仍是 LF
        data = data.replace(b'\r\n', b'\n').replace(b'\n', b'\r\n')
        if not data.startswith(b'\xef\xbb\xbf'):
            data = b'\xef\xbb\xbf' + data
    return data


def check_template(fname, data):
    """校验占位符并返回替换成最大长度后的字节数。"""
    out = 0
    pos = 0
    seen = 0
    for m in PH_RE.finditer(data):
        key = m.group(1).decode('ascii', 'replace')
        if key not in PH_MAX_LEN:
            raise ValueError('usb-dist/root/%s: unknown placeholder {{%s}} (only {{IP}} and {{HOST}} are supported)'
                             % (fname, key))
        out += (m.start() - pos) + PH_MAX_LEN[key]
        pos = m.end()
        seen += 1
    if data.count(b'{{') != seen:
        raise ValueError('usb-dist/root/%s: unclosed placeholder' % fname)
    return out + len(data) - pos


def collect_templates():
    """读取 usb-dist/root/ 下的模板，返回 [(文件, 宏前缀, 盘上名, 内容, 最大长度)]。"""
    items, missing = [], []
    for fname, macro, disk_name in TEMPLATES:
        full = os.path.join(ROOT, fname)
        if not os.path.isfile(full):
            missing.append(fname)
            continue
        data = read_payload(full)
        items.append((fname, macro, disk_name, data, check_template(fname, data)))
    return items, missing


def collect():
    """按文件夹顺序收集 usb-dist 下的文件，目录内按名字排序保证输出稳定。"""
    items, missing = [], []
    for sub, dir_id, _label in FOLDERS:
        path = os.path.join(DIST, sub)
        if not os.path.isdir(path):
            missing.append('usb-dist/%s/' % sub)
            continue
        for name in sorted(os.listdir(path)):
            full = os.path.join(path, name)
            low = name.lower()
            if not os.path.isfile(full):
                continue
            if low in SKIP_NAMES or name.startswith('.') or low.endswith(SKIP_SUFFIX):
                continue
            items.append((name, read_payload(full), dir_id, SHORT_NAME.get(name, '')))
        if not any(i[2] == dir_id for i in items):
            missing.append('usb-dist/%s/（空）' % sub)
    return items, missing


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', default=os.path.join(HERE, '..', 'build', 'msc_files.h'))
    args = ap.parse_args()

    items, missing = collect()
    for m in missing:
        sys.stderr.write('[warn] missing %s; it will not be included in the virtual drive\n' % m)

    if not items:
        sys.stderr.write('[error] no files to pack in usb-dist/\n')
        return 1

    try:
        tpls, missing_tpl = collect_templates()
    except ValueError as e:
        sys.stderr.write('[error] %s\n' % e)
        return 1
    if missing_tpl:
        for m in missing_tpl:
            sys.stderr.write('[error] missing template usb-dist/root/%s\n' % m)
        return 1

    bundle = build_bundle(items)

    parts = []
    parts.append('/*\n'
                 ' * msc_files.h —— 虚拟盘与网页下载的文件内容（自动生成，不要手改）\n'
                 ' *\n'
                 ' * 由 tools/gen_msc_files.py 生成，源文件是 usb-dist/ 下的内容。\n'
                 ' * 文件内容放在 Flash 里，虚拟盘读扇区时直接从 XIP 拷贝，不占 RAM。\n'
                 ' */\n'
                 '#ifndef _MSC_FILES_H_\n'
                 '#define _MSC_FILES_H_\n\n'
                 '#include <stdint.h>\n\n'
                 'typedef struct {\n'
                 '    const uint16_t *name16;     /* UTF-16 长文件名，不含结束符 */\n'
                 '    uint8_t         name_len;   /* 字符数 */\n'
                 '    uint8_t         dir;        /* 0 = Windows插件，1 = Linux驱动 */\n'
                 '    const char     *sfn;        /* 指定 8.3 短名，NULL = 自动推导 */\n'
                 '    const uint8_t  *data;\n'
                 '    uint32_t        size;\n'
                 '} msc_pack_t;\n\n'
                 '/* 根目录现场生成文件的模板（usb-dist/root/），运行时替换 {{IP}} / {{HOST}} */\n')

    for i, (_fname, macro, disk_name, data, max_out) in enumerate(tpls):
        parts.append('/* %s（%d 字节，替换后最长 %d 字节） */\n' % (disk_name, len(data), max_out))
        parts.append(hex_array('msc_t%d' % i, data))
        parts.append('#define %-20s msc_t%d\n' % (macro, i))
        parts.append('#define %-20s %du\n' % (macro + '_LEN', len(data)))
        parts.append('#define %-20s %du\n\n' % (macro + '_MAX', max_out))

    parts.append('/* ---- 虚拟盘上的静态文件 ---- */\n')


    table = []
    for i, (disk_name, data, folder, sfn) in enumerate(items):
        units = utf16_units(disk_name)
        if len(units) > 255:
            sys.stderr.write('[error] file name too long: %s\n' % disk_name)
            return 1
        parts.append('/* %s/%s（%d 字节） */\n' % (FOLDER_NAME[folder], disk_name, len(data)))
        parts.append(u16_array('msc_n%d' % i, units))
        parts.append(hex_array('msc_d%d' % i, data))
        if sfn:
            parts.append('static const char msc_s%d[] = "%s";\n' % (i, sfn))
        parts.append('\n')
        table.append('    { msc_n%d, %d, %d, %s, msc_d%d, %d },' %
                     (i, len(units), folder,
                      ('msc_s%d' % i) if sfn else 'NULL', i, len(data)))

    parts.append('static const msc_pack_t MSC_PACK[] = {\n')
    parts.append('\n'.join(table))
    parts.append('\n};\n\n')
    parts.append('#define MSC_PACK_COUNT %du\n\n' % len(items))

    parts.append('/* 网页「下载安装包」下发的 zip（%d 字节） */\n' % len(bundle))
    parts.append(hex_array('MSC_BUNDLE', bundle))
    parts.append('#define MSC_BUNDLE_LEN %du\n' % len(bundle))
    parts.append('#define MSC_BUNDLE_NAME "%s"\n\n' % BUNDLE_NAME)
    parts.append('#endif /* _MSC_FILES_H_ */\n')

    out = os.path.abspath(args.out)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, 'w', encoding='utf-8', newline='\n') as f:
        f.write(''.join(parts))

    total = sum(len(d) for _n, d, _f, _s in items)
    print('[msc] %d files / %d bytes, %d templates, zip %d bytes -> %s'
          % (len(items), total, len(tpls), len(bundle), out))
    return 0


if __name__ == '__main__':
    sys.exit(main())
