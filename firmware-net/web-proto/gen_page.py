#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""把 web-proto/firmware.html 转成同级固件目录的 src/webui_page.h。

固件里的网页是 C 常量（无文件系统），改完 HTML 需要重新生成：
    python web-proto/gen_page.py

同时生成两份：
  · WEB_PAGE      —— 未压缩 HTML（给不带 Accept-Encoding 的客户端兜底）
  · WEB_PAGE_GZ   —— gzip 压缩后的字节，正常浏览器走这条

固件 src/webui.c 有编译期断言：
    WEB_PAGE_GZ_LEN + 179 <= TCP_SND_BUF   (lwIP: 26 * 1460 = 37960)
因此本脚本只对**写进固件的副本**做保守的无损语义压缩（firmware.html 源文件保持可读）：
  · CSS：去注释、压缩空白与 {} ; 周围空格、长 hex 颜色缩写；
  · JS：去注释，仅在防 token 粘连处留空格、保留 ASI 所需换行；
  · HTML：去掉会在加载时立即被 I18N 覆盖的重复初始文本与属性、折叠标签间空白。
脚本检查 gzip 体积并打印余量；超限时默认仍生成并提示所需 TCP_SND_BUF（STRICT_GZ_LIMIT=True 可改为报错退出）。
gzip 编码优先用可选包 Zopfli（python -m pip install zopfli），未安装自动回退标准库 gzip。
"""
import gzip
import io
import os
import re

try:
    # 可选：Zopfli 生成 100% 标准 gzip，比 zlib level 9 再小约 5%；未安装则自动用标准库
    from zopfli.gzip import compress as _zopfli_gz
except ImportError:
    _zopfli_gz = None

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, 'firmware.html')
DST = os.path.join(HERE, '..', 'src', 'webui_page.h')

TCP_SND_BUF = 26 * 1460          # src/lwipopts.h: TCP_MSS = 1460, TCP_SND_BUF = 26*TCP_MSS
GZ_OVERHEAD = 179                # src/webui.c 静态断言里的余量
STRICT_GZ_LIMIT = False           # True 时 gzip 超 TCP_SND_BUF 直接报错退出

HEADER = '''/* SPDX-License-Identifier: MIT */
/*
 * webui_page.h — 内嵌 Web 页面（单页 HTML + CSS + JS，原始 %d KB / gzip %d KB）
 *
 * ⚠ 本文件由 web-proto/firmware.html 自动生成，不要手改。
 *   改页面请改源文件后重新生成：python web-proto/gen_page.py
 *
 * 页面结构：
 *   · 顶栏：设备名称（设置里可改）+ 主题切换 + 连接状态
 *   · 看板：10 路转速 / 占空比 / 状态 + 温度/异常筛选 + 按转速旋转的风扇图标
 *   · 详情：实时转速占空比 + 7 点温度-占空比曲线（拖拽 / 输入框 / 方向键编辑）
 *           + 固定占空比滑块 / 温度输入 / 报警 / 起转
 *           + 保存（写 Flash）/ 还原 / 复制到其他通道
 *   · 设置：语言 / 深浅色 / 12 套配色 / 设备名 / IP / U 盘模式 / 探头诊断 / 预设 / 配置导入导出
 *
 * 语义：网页只写配置、不直接下发占空比；输出由控制环按配置计算。
 * 数据接口：GET /api/status、POST /api/save、POST /api/control(...)。
 * 每 2 秒轮询 /api/status 刷新实时量（详情页不覆盖正在编辑的草稿）。
 * 不引外部 CDN —— 设备无外网（也不下发默认网关）。
 *
 * 请求头带 gzip 的走 WEB_PAGE_GZ（webui.c 自动判断），否则回落 WEB_PAGE 明文。
 * 两份都在 Flash，不占 RAM。
 */
#ifndef _WEBUI_PAGE_H_
#define _WEBUI_PAGE_H_

/* ---- gzip 压缩版（首选） ---- */
#define WEB_PAGE_GZ_LEN %d
static const unsigned char WEB_PAGE_GZ[WEB_PAGE_GZ_LEN] = {
'''

PLAIN_HEADER = '''};

/* ---- 明文兜底版（同一打包 HTML，未做 gzip） ---- */
static const char WEB_PAGE[] =
'''

TAIL = ''';

#endif /* _WEBUI_PAGE_H_ */
'''


def esc(s):
    return (s.replace('\\', '\\\\').replace('"', '\\"')
            .replace('\n', '\\n').replace('\r', '\\r'))


def gz_compress(raw):
    # mtime=0 让相同输入生成完全相同的字节，方便 diff / 复现
    if _zopfli_gz is not None:
        return _zopfli_gz(raw)
    buf = io.BytesIO()
    with gzip.GzipFile(fileobj=buf, mode='wb', compresslevel=9, mtime=0) as f:
        f.write(raw)
    return buf.getvalue()


# ---------------- 仅用于生成固件内嵌副本的保守压缩 ----------------
_JS_PUNCTS = ('>>>=', '===', '!==', '>>>', '<<=', '>>=', '**=', '&&=', '||=', '??=',
              '=>', '==', '!=', '<=', '>=', '++', '--', '&&', '||', '??', '?.',
              '**', '<<', '>>', '+=', '-=', '*=', '/=', '%=', '&=', '|=', '^=')
_JS_KEEP_AFTER = {'return', 'throw', 'else', 'case', 'in', 'of', 'instanceof', 'typeof',
                  'void', 'delete', 'new', 'yield', 'await', ';', '{', '}', '(', '[', ',',
                  ':', '=', '=>', '+', '-', '*', '/', '%', '&&', '||', '??', '==', '===',
                  '!=', '!==', '<', '>', '?', '<=', '>='}
_JS_KEEP_BEFORE = {';', ')', ']', '}', ',', '.', ':', '?', 'else', 'catch', 'finally',
                   'in', 'of', 'instanceof', '=', '=>', '+', '-', '*', '/', '%', '&&',
                   '||', '??', '==', '===', '<', '>', '<=', '>=', '?.'}
_JS_KEYWORDS = {'return', 'throw', 'new', 'delete', 'void', 'typeof', 'instanceof',
                'in', 'of', 'case', 'yield', 'await', 'else', 'var', 'let', 'const'}


def minify_js(src):
    """去 JS 注释与多余空白；不插入分号，不改变 token 边界或 ASI 语义。"""
    toks = []
    i, n = 0, len(src)
    prev_val, prev_type, nl = None, None, False
    while i < n:
        c = src[i]
        if c.isspace():
            if c == '\n':
                nl = True
            i += 1
            continue
        if c == '/' and i + 1 < n and src[i + 1] == '*':
            j = src.find('*/', i + 2)
            if j < 0:
                raise ValueError('未闭合的块注释')
            if '\n' in src[i:j]:
                nl = True
            i = j + 2
            continue
        if c == '/' and i + 1 < n and src[i + 1] == '/':
            j = src.find('\n', i + 2)
            nl = True
            i = n if j < 0 else j
            continue
        if c in "'\"`":
            q, j = c, i + 1
            while j < n:
                if src[j] == '\\':
                    j += 2
                    continue
                if src[j] == q:
                    j += 1
                    break
                j += 1
            val, typ = src[i:j], 's'
            i = j
        elif c.isalpha() or c in '_$' or ord(c) > 127:
            j = i + 1
            while j < n and (src[j].isalnum() or src[j] in '_$' or ord(src[j]) > 127):
                j += 1
            val, typ = src[i:j], 'i'
            i = j
        elif c.isdigit() or (c == '.' and i + 1 < n and src[i + 1].isdigit()):
            j = i + 1
            while j < n and (src[j].isalnum() or src[j] in '.xX_'):
                j += 1
            val, typ = src[i:j], 'n'
            i = j
        elif c == '/' and not (
                prev_type in ('i', 'n', 's') and prev_val not in _JS_KEYWORDS
                or prev_val in (')', ']', '}', '++', '--')):
            j, incl, ok = i + 1, False, False
            while j < n:
                ch = src[j]
                if ch == '\\':
                    j += 2
                    continue
                if ch == '\n':
                    break
                if ch == '[':
                    incl = True
                elif ch == ']':
                    incl = False
                elif ch == '/' and not incl:
                    j += 1
                    ok = True
                    break
                j += 1
            if ok:
                while j < n and src[j].isalpha():
                    j += 1
                val, typ = src[i:j], 'r'
                i = j
            else:
                val, typ, i = c, 'p', i + 1
        else:
            m = next((p for p in _JS_PUNCTS if src.startswith(p, i)), None)
            if m:
                val, i = m, i + len(m)
            else:
                val, i = c, i + 1
            typ = 'p'
        if toks:
            if nl:
                if prev_val not in _JS_KEEP_AFTER and val not in _JS_KEEP_BEFORE:
                    toks.append('\n')
                else:
                    a, b = prev_val[-1], val[0]
                    if (a.isalnum() or a in '_$') and (b.isalnum() or b in '_$'):
                        toks.append(' ')
            else:
                a, b = prev_val[-1], val[0]
                need = (a.isalnum() or a in '_$') and (b.isalnum() or b in '_$')
                if prev_type == 'n' and b == '.':
                    need = True
                if a == b and a in '+-':
                    need = True
                if a == '/' and b in '/*':
                    need = True
                if need:
                    toks.append(' ')
        toks.append(val)
        prev_val, prev_type, nl = val, typ, False
    return ''.join(toks)


def minify_css(css):
    css = re.sub(r'/\*[\s\S]*?\*/', '', css)
    css = re.sub(r'\s+', ' ', css)
    # 只压缩 {} ; 和 :后、,后空白：不影响 calc() 的 + - 空格，也不影响选择器优先级
    css = re.sub(r'\s*([{};])\s*', r'\1', css)
    css = css.replace(';}', '}').replace(': ', ':').replace(', ', ',')

    def hexsub(m):
        h = m.group(0).lower()
        if h[1] == h[2] and h[3] == h[4] and h[5] == h[6]:
            return '#' + h[1] + h[3] + h[5]
        return h

    css = re.sub(r'\b#[0-9A-Fa-f]{6}\b', hexsub, css)
    return css.strip()


def minify_html(src):
    a, b = src.index('<style>') + 7, src.index('</style>')
    src = src[:a] + minify_css(src[a:b]) + src[b:]

    h1, h2 = src.index('<script>') + 8, src.index('</script>')
    src = src[:h1] + minify_js(src[h1:h2]) + src[h2:]

    m1, m2 = src.rfind('<script>') + 8, src.rindex('</script>')
    src = src[:m1] + minify_js(src[m1:m2]) + src[m2:]

    bs = src.index('<body>') + 6
    be = src.index('<script>', src.index('</head>'))
    body = src[bs:be]
    # applyLangStatic() 在首帧前同步执行，这些初始文本/属性会被 I18N 立即覆盖
    body = re.sub(r'(<[^<>]+data-i18n="[^"]+"[^<>]*>)((?:(?!</?)[^<>])*)</',
                  lambda mm: mm.group(1) + '</', body)
    body = re.sub(r'title="[^"]*"([^>]*data-i18n-title=)', r'\1', body)
    body = re.sub(r'placeholder="[^"]*"([^>]*data-i18n-ph=)', r'\1', body)
    body = re.sub(r'aria-label="[^"]*"([^>]*data-i18n-aria=)', r'\1', body)
    body = re.sub(r'>\s+<', '><', body)
    body = re.sub(r'\s+', ' ', body)
    src = src[:bs] + body.strip() + src[be:]
    return src


def main():
    html = open(SRC, 'rb').read().decode('utf-8')
    # 统一换行：避免 CRLF 混进 C 字符串
    html = html.replace('\r\n', '\n').replace('\r', '\n')

    packed = minify_html(html)
    raw = packed.encode('utf-8')
    gz = gz_compress(raw)
    need_buf = len(gz) + GZ_OVERHEAD
    if need_buf > TCP_SND_BUF:
        # 向上取到 2 个 TCP_MSS 的倍数，方便留一点后续微调余量
        mss = 1460
        n_mss = (need_buf + mss - 1) // mss + 1
        msg = ('gzip %d B + %d 开销 = %d B，超过默认 TCP_SND_BUF %d B（超 %d B）\n'
               '  固件编译会被 webui.c 静态断言拦截：请把 src/lwipopts.h 的 TCP_SND_BUF\n'
               '  从 (%d * TCP_MSS) 调大到至少 %d B（建议写成 (%d * TCP_MSS) = %d B）后重新编译固件。'
               % (len(gz), GZ_OVERHEAD, need_buf, TCP_SND_BUF, need_buf - TCP_SND_BUF,
                  TCP_SND_BUF // 1460, need_buf, n_mss, n_mss * mss))
        if STRICT_GZ_LIMIT:
            raise SystemExit(msg)
        print('【TCP_SND_BUF 超限提醒】\n' + msg)
    # 明文体积不受 uint16_t 限制（webui.c 的 resp_len/http_send 已用 uint32_t）

    # 明文按固定长度切片为相邻 C 字符串字面量，既不注入额外换行，也避免超长单行
    chunks = [packed[i:i + 160] for i in range(0, len(packed), 160)] or ['']
    out = [HEADER % (len(raw) // 1024, (len(gz) + 1023) // 1024, len(gz))]
    for i in range(0, len(gz), 16):
        out.append('    ' + ','.join('0x%02X' % b for b in gz[i:i + 16]) + ',\n')
    out.append(PLAIN_HEADER)
    out.append(''.join('    "' + esc(c) + '"\n' for c in chunks))
    out.append(TAIL)

    os.makedirs(os.path.dirname(os.path.abspath(DST)), exist_ok=True)
    # newline='' ：不要把 C 字符串里的 \n 转成真换行
    with open(DST, 'w', encoding='utf-8', newline='') as f:
        f.write(''.join(out))
    print('generated %s [zopfli=%s]: packed html %d B -> gzip %d B (limit %d B, margin %d B), %d chunks'
          % (DST, 'yes' if _zopfli_gz is not None else 'no', len(raw), len(gz), TCP_SND_BUF - GZ_OVERHEAD,
             TCP_SND_BUF - GZ_OVERHEAD - len(gz), len(chunks)))


if __name__ == '__main__':
    main()
