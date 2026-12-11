#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""源码卫生检查（CI 用）。

检查项：
  1. 所有文本文件必须是 UTF-8（无 BOM）——禁止再混入 GBK 文件；
  2. 工程自有代码中不得出现连续问号 "??"（中文被错误转码成 '?' 的痕迹）；
  3. 工程自有 C 代码（注释/字符串之外）不得出现全角标点，
     例如全角分号 "；"、全角括号 "（）"——它们会造成编译错误；
  4. 工程自有源码使用 CRLF 换行，且文件以换行结尾（Keil/AC5 环境约定）。

HAL / CMSIS / FreeRTOS / lwIP 官方源码与第三方 readme 只检查编码（第 1 项），
不做全角问号等风格检查，避免对上游代码产生噪音。

退出码：0 = 全部通过；1 = 存在问题。

用法：
    python tools/check_source_hygiene.py            # 检查整个仓库
    python tools/check_source_hygiene.py <path>...  # 只检查指定文件/目录
"""

import os
import re
import sys

# ---------------------------------------------------------------------------
# 配置
# ---------------------------------------------------------------------------

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

SKIP_DIRS = {'Output', '.git', '.idea', '.vs'}

TEXT_EXTS = {'.c', '.h', '.s', '.md', '.txt'}
SOURCE_EXTS = {'.c', '.h', '.s'}
ASM_EXTS = {'.s'}

# 上游/第三方代码：只查编码，不做风格检查
THIRD_PARTY_PREFIXES = (
    'Drivers/CMSIS/',
    'Drivers/STM32F4xx_HAL_Driver/',
    'Middlewares/FreeRTOS/',
    'Middlewares/lwip/src/',
)

# 这些文件保持 ANSI/GBK：Windows 批处理在中文控制台下需要 GBK 才能正确回显
ALLOW_ANSI_FILES = {
    'keilkill.bat',
    'stlink_winusb_install.bat',
    'stlink_winusb_uninstall.bat',
}

# 全角标点（出现在 C 代码里通常意味着中文输入法误输入）
FULLWIDTH_CHARS = '；，、（）【】《》“”‘’：？！＝＋－＊／％＃＄＆～｜'
FULLWIDTH_RE = re.compile('[' + re.escape(FULLWIDTH_CHARS) + ']')

LOST_CJK_RE = re.compile(r'\?{2,}')


class Finding(object):
    def __init__(self, level, path, line, message):
        self.level = level          # 'ERROR' | 'WARN'
        self.path = path
        self.line = line
        self.message = message

    def __str__(self):
        loc = self.path if not self.line else '%s:%d' % (self.path, self.line)
        return '%-5s %-58s %s' % (self.level, loc, self.message)


def is_third_party(rel):
    rel = rel.replace('\\', '/')
    return any(rel.startswith(p) for p in THIRD_PARTY_PREFIXES)


def norm(path):
    return os.path.relpath(path, ROOT).replace('\\', '/')


def code_only_segments(text, asm=False):
    """逐行返回“注释与字符串之外”的代码片段。

    asm=True 时按 ARM 汇编规则把 ';' 当行注释起始；否则按 C 规则处理
    '//'、'/* */'、字符串和字符常量。注释/字符串内容以空格替代，
    因此既能定位行号，又不会误报注释里的全角标点。
    """
    out = []
    i, n = 0, len(text)
    line = 1
    buf = []
    state = 'code'          # code | line_comment | block_comment | string | char

    while i < n:
        ch = text[i]
        nxt = text[i + 1] if i + 1 < n else ''

        if ch == '\n':
            out.append((line, ''.join(buf)))
            buf = []
            line += 1
            if state == 'line_comment':
                state = 'code'
            i += 1
            continue

        if state == 'code':
            if asm and ch == ';':
                state = 'line_comment'
                buf.append(' ')
                i += 1
                continue
            if ch == '/' and nxt == '/':
                state = 'line_comment'
                buf.append(' ')
                i += 2
                continue
            if ch == '/' and nxt == '*':
                state = 'block_comment'
                buf.append(' ')
                i += 2
                continue
            if ch == '"':
                state = 'string'
                buf.append(' ')
                i += 1
                continue
            if ch == "'":
                state = 'char'
                buf.append(' ')
                i += 1
                continue
            buf.append(ch)
            i += 1
            continue

        if state == 'line_comment':
            i += 1
            continue

        if state == 'block_comment':
            if ch == '*' and nxt == '/':
                state = 'code'
                i += 2
                continue
            i += 1
            continue

        # string / char
        if ch == '\\':
            i += 2
            continue
        if (state == 'string' and ch == '"') or (state == 'char' and ch == "'"):
            state = 'code'
        i += 1

    if buf:
        out.append((line, ''.join(buf)))
    return out


def check_encoding(path, rel, raw, findings):
    if raw.startswith(b'\xef\xbb\xbf'):
        findings.append(Finding('ERROR', rel, 0, '含 UTF-8 BOM，请保存为无 BOM UTF-8'))
        return None
    try:
        return raw.decode('utf-8')
    except UnicodeDecodeError as exc:
        findings.append(Finding('ERROR', rel, 0,
                                '不是合法 UTF-8（%s）——请转换为 UTF-8 无 BOM' % exc.reason))
        return None


def check_file(path, findings):
    rel = norm(path)
    name = os.path.basename(path)
    if name in ALLOW_ANSI_FILES:
        return

    ext = os.path.splitext(name)[1].lower()
    try:
        with open(path, 'rb') as f:
            raw = f.read()
    except OSError as exc:
        findings.append(Finding('WARN', rel, 0, '无法读取: %s' % exc))
        return

    text = check_encoding(path, rel, raw, findings)
    if text is None:
        return

    third_party = is_third_party(rel)
    if third_party or ext not in SOURCE_EXTS:
        return

    asm = ext in ASM_EXTS

    # --- 中文被转码成 '?' 的痕迹（汇编多为英文注释，跳过）---
    if not asm:
        for lineno, line in enumerate(text.splitlines(), 1):
            if LOST_CJK_RE.search(line):
                findings.append(Finding('ERROR', rel, lineno,
                                        '疑似中文被转码成 "??"（请还原注释内容）'))

    # --- 代码中出现全角标点 ---
    for lineno, segment in code_only_segments(text, asm=asm):
        m = FULLWIDTH_RE.search(segment)
        if m:
            findings.append(Finding('ERROR', rel, lineno,
                                    '代码中出现全角字符 %r（应为半角）' % m.group(0)))

    # --- 换行风格与文件结尾 ---
    if b'\n' in raw:
        lone_lf = raw.count(b'\n') - raw.count(b'\r\n')
        if lone_lf > 0:
            findings.append(Finding('ERROR', rel, 0,
                                    '存在 %d 处 LF 换行，本工程约定 CRLF' % lone_lf))
    if raw and not raw.endswith(b'\n'):
        findings.append(Finding('ERROR', rel, 0, '文件末尾缺少换行'))


def gather(targets):
    files = []
    for target in targets:
        if os.path.isfile(target):
            files.append(os.path.abspath(target))
            continue
        for dirpath, dirnames, filenames in os.walk(target):
            dirnames[:] = [d for d in dirnames if d not in SKIP_DIRS]
            for fn in filenames:
                if os.path.splitext(fn)[1].lower() in TEXT_EXTS:
                    files.append(os.path.join(dirpath, fn))
    return files


def main(argv):
    targets = argv[1:] or [ROOT]
    files = gather(targets)
    findings = []
    for path in sorted(set(files)):
        check_file(path, findings)

    print('检查文件数: %d（根目录: %s）' % (len(files), ROOT))
    errors = [f for f in findings if f.level == 'ERROR']
    warns = [f for f in findings if f.level == 'WARN']
    for f in errors + warns:
        print(f)

    print('')
    print('结果: %d error, %d warning' % (len(errors), len(warns)))
    if errors:
        print('源码卫生检查未通过。')
        return 1
    print('源码卫生检查通过。')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
