#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""把 web-proto/firmware.html 转成同级固件目录的 src/webui_page.h。

固件里的网页是 C 常量（无文件系统），改完 HTML 需要重新生成：
    python web-proto/gen_page.py

同时生成两份：
  · WEB_PAGE      —— 原样 HTML（33 KB），给不带 Accept-Encoding 的客户端兜底
  · WEB_PAGE_GZ   —— gzip 压缩后的字节（约 8 KB），正常浏览器走这条

为什么要 gzip：USB 全速网卡的吞吐有限，33 KB 页面要几十个 TCP 段 +
几十次 USB IN 传输，期间占用大量主循环时间，是最容易触发卡顿/断连的一段。
压到 8 KB 后传输时间减少约 75%，既省 Flash 也大幅降低失败概率。
"""
import gzip
import io
import os

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, 'firmware.html')
DST = os.path.join(HERE, '..', 'src', 'webui_page.h')

HEADER = '''/* SPDX-License-Identifier: MIT */
/*
 * webui_page.h — 内嵌 Web 页面（单页 HTML + CSS + JS，原始 %d KB / gzip %d KB）
 *
 * ⚠ 本文件由 web-proto/firmware.html 自动生成，不要手改。
 *   改页面请改源文件后重新生成：python web-proto/gen_page.py
 *
 * 页面结构：
 *   · 顶栏：设备名称（设置里可改，20 字符）+ 型号 / 域名 / IP / SN
 *   · 看板：10 路转速 / 占空比 / 在线状态 + 按转速旋转的风扇图标，点卡片进详情
 *   · 详情：实时转速占空比 + 7 点温度-占空比曲线（拖拽编辑）
 *           + 控制方式（曲线 / 固定）/ 温度输入 / 当前点 / 报警开关
 *           + 保存（写 Flash）/ 复制到其他通道（含全选）
 *
 * 语义：网页只写配置、不直接下发占空比；输出由控制环按配置计算。
 * 数据接口：GET /api/status、POST /api/save、POST /api/control(copy/name/led/ip...)。
 * 每 2 秒轮询 /api/status 刷新实时量（详情页不覆盖正在编辑的草稿）。
 * 不引外部 CDN —— 设备无外网（也不下发默认网关）。
 *
 * 请求头带 Accept-Encoding: gzip 的走 WEB_PAGE_GZ（webui.c 自动判断），
 * 否则回落 WEB_PAGE 明文。两份都在 Flash，不占 RAM。
 */
#ifndef _WEBUI_PAGE_H_
#define _WEBUI_PAGE_H_

/* ---- gzip 压缩版（首选） ---- */
#define WEB_PAGE_GZ_LEN %d
static const unsigned char WEB_PAGE_GZ[WEB_PAGE_GZ_LEN] = {
'''

PLAIN_HEADER = '''};

/* ---- 原样明文版（客户端不支持 gzip 时兜底） ---- */
static const char WEB_PAGE[] =
'''

TAIL = ''';

#endif /* _WEBUI_PAGE_H_ */
'''


def esc(s):
    return s.replace('\\', '\\\\').replace('"', '\\"')


def gz_compress(raw):
    # mtime=0 让相同输入生成完全相同的字节，方便 diff / 复现
    buf = io.BytesIO()
    with gzip.GzipFile(fileobj=buf, mode='wb', compresslevel=9, mtime=0) as f:
        f.write(raw)
    return buf.getvalue()


def main():
    raw = open(SRC, 'rb').read()
    gz = gz_compress(raw)

    html = raw.decode('utf-8')
    # 统一换行：源文件可能是 CRLF（Windows 编辑器保存的），
    # 直接按 '\n' 切会留下一堆 '\r'，拼进 C 字符串就成了裸回车 —— 编译报
    # "missing terminating \" character"。
    html = html.replace('\r\n', '\n').replace('\r', '\n')
    lines = html.split('\n')
    if lines and lines[-1] == '':
        lines.pop()

    out = [HEADER % (len(raw) // 1024, (len(gz) + 1023) // 1024, len(gz))]
    # 每行 16 字节，C 数组
    for i in range(0, len(gz), 16):
        out.append('    ' + ','.join('0x%02X' % b for b in gz[i:i + 16]) + ',\n')
    out.append(PLAIN_HEADER)
    out.append('\n'.join('    "' + esc(ln) + '\\n"' for ln in lines))
    out.append(TAIL)

    # newline='' ：不要替我们翻译换行，否则 C 字符串里的 \n 会变成真换行
    with open(DST, 'w', encoding='utf-8', newline='') as f:
        f.write(''.join(out))
    print('generated %s: html %d B -> gzip %d B (%.0f%%), %d lines'
          % (os.path.relpath(DST, HERE), len(raw), len(gz),
             100.0 * len(gz) / len(raw), len(lines)))


if __name__ == '__main__':
    main()
