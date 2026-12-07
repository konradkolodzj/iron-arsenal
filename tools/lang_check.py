#!/usr/bin/env python3
"""Check the Polish translation tables (src/lang/pl_*.inc) against the texts the code translates.

  python tools/lang_check.py            all of src/
  python tools/lang_check.py ui.cpp     report only for these source files (the tables are always read whole)

Reports:
  MISSING    tr("...") / trf / trn / trw / N_ texts with no Polish entry
  FORMAT     an entry whose %d / %s ... differ from the English (order and kind must match)
  PLURAL     a trn() entry without exactly three forms "one|few|many"
  DUPLICATE  the same English text twice with different Polish texts
  PERCENT    a Polish text with a lone % that the English doesn't have (texts often end up as printf formats)
  UNWRAPPED  English text in an ImGui call or notify() that is not passed through tr() (a heuristic)
  UNUSED     entries no code uses (only with --unused)
Exit code 1 if anything but UNUSED / UNWRAPPED was found.
"""
import os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, 'src')

LIT = r'"(?:[^"\\\n]|\\.)*"'
LITS = r'(?:%s\s*)+' % LIT


def unescape(body):
    out = bytearray()
    i = 0
    b = body.encode('utf-8')
    while i < len(b):
        c = b[i]
        if c == 0x5C and i + 1 < len(b):
            n = chr(b[i + 1])
            simple = {'n': 10, 't': 9, 'r': 13, '"': 34, '\\': 92, "'": 39, '?': 63, 'a': 7, 'b': 8, 'f': 12, 'v': 11}
            if n in simple:
                out.append(simple[n]); i += 2
            elif n == 'x':
                j = i + 2
                while j < len(b) and chr(b[j]) in '0123456789abcdefABCDEF': j += 1
                out.append(int(b[i + 2:j], 16) & 0xFF); i = j
            elif n in '01234567':
                j = i + 1
                while j < len(b) and j < i + 4 and chr(b[j]) in '01234567': j += 1
                out.append(int(b[i + 1:j], 8) & 0xFF); i = j
            else:
                out.append(b[i + 1]); i += 2
        else:
            out.append(c); i += 1
    return out.decode('utf-8', errors='replace')


def lits_value(s):
    return ''.join(unescape(m[1:-1]) for m in re.findall(LIT, s))


def strip_code(text):
    """blank out comments (keeping line numbers and string literals)"""
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == '"':
            j = i + 1
            while j < n and text[j] != '"':
                j += 2 if text[j] == '\\' else 1
            out.append(text[i:j + 1]); i = j + 1
        elif c == "'":
            j = i + 1
            while j < n and text[j] != "'":
                j += 2 if text[j] == '\\' else 1
            out.append(text[i:j + 1]); i = j + 1
        elif text.startswith('//', i):
            j = text.find('\n', i)
            j = n if j < 0 else j
            out.append(' ' * (j - i)); i = j
        elif text.startswith('/*', i):
            j = text.find('*/', i + 2)
            j = n if j < 0 else j + 2
            out.append(''.join(ch if ch == '\n' else ' ' for ch in text[i:j])); i = j
        else:
            out.append(c); i += 1
    return ''.join(out)


def key_of(s):
    k = s.find('##')
    return s if k < 0 else s[:k]


def has_letters(s):
    return len(re.findall(r'[A-Za-z]', s)) >= 2


def read_tables():
    entries = []  # (key, value, file, line)
    d = os.path.join(SRC, 'lang')
    for fn in sorted(os.listdir(d)):
        if not fn.endswith('.inc'): continue
        text = strip_code(open(os.path.join(d, fn), encoding='utf-8').read())
        for m in re.finditer(r'\{\s*(%s),\s*(%s)\}' % (LITS, LITS), text):
            line = text.count('\n', 0, m.start()) + 1
            entries.append((lits_value(m.group(1)), lits_value(m.group(2)), fn, line))
    return entries


SPEC = re.compile(r'%(?:%|[-+ #0]*(?:\d+|\*)?(?:\.(?:\d+|\*))?(?:hh|h|ll|l|z|j|t|L)?[diouxXfFeEgGaAcspn])')


def specs(s):
    return [x for x in SPEC.findall(s) if x != '%%']


def stray_percent(s):
    """a % that starts no printf conversion: printf (and ImGui) would misread it, or the C runtime aborts"""
    return '%' in SPEC.sub('', s)


UI_CALLS = ('Text', 'TextColored', 'TextWrapped', 'TextDisabled', 'BulletText', 'Button', 'SmallButton', 'Checkbox',
            'RadioButton', 'SliderInt', 'SliderFloat', 'Combo', 'SetTooltip', 'SeparatorText', 'CollapsingHeader',
            'BeginTabItem', 'Selectable', 'MenuItem', 'Begin', 'TreeNode', 'LabelText', 'DragFloat', 'DragInt',
            'InputText', 'InputInt', 'BeginChild', 'BeginCombo', 'OpenPopup', 'BeginPopup', 'BeginPopupModal', 'AddText',
            'notify', 'floatText', 'addFloat', 'refuse', 'inform', 'fail', 'err', 'note', 'warn')


def scan_sources(only):
    uses = {}      # key -> [(file, line, kind)]
    unwrapped = []
    for fn in sorted(os.listdir(SRC)):
        if not (fn.endswith('.cpp') or fn.endswith('.h')) or fn in ('lang.cpp', 'lang.h', 'autotest.cpp'): continue
        text = strip_code(open(os.path.join(SRC, fn), encoding='utf-8').read())
        wrapped_spans = []
        for m in re.finditer(r'(?<![A-Za-z0-9_])(tr|trf|trw|N_)\s*\(\s*(%s)' % LITS, text):
            v = key_of(lits_value(m.group(2)))
            line = text.count('\n', 0, m.start()) + 1
            wrapped_spans.append((m.start(2), m.end(2)))
            if has_letters(v) or v.strip():
                uses.setdefault(v, []).append((fn, line, m.group(1)))
        for m in re.finditer(r'(?<![A-Za-z0-9_])trn\s*\(([^,"]*?),\s*(%s),\s*(%s)\)' % (LITS, LITS), text):
            line = text.count('\n', 0, m.start()) + 1
            wrapped_spans.append((m.start(2), m.end(3)))
            uses.setdefault(lits_value(m.group(3)), []).append((fn, line, 'trn'))
        if only and fn not in only: continue
        # heuristic: literals with English words inside the argument list of a UI call, not wrapped
        call = re.compile(r'(?<![A-Za-z0-9_])(%s)\s*\(' % '|'.join(UI_CALLS))
        for m in call.finditer(text):
            # the argument list up to the matching parenthesis
            depth, j = 1, m.end()
            while j < len(text) and depth:
                ch = text[j]
                if ch == '"':
                    k = j + 1
                    while k < len(text) and text[k] != '"': k += 2 if text[k] == '\\' else 1
                    j = k + 1; continue
                if ch == '(': depth += 1
                elif ch == ')': depth -= 1
                j += 1
            args = text[m.end():j - 1]
            for lm in re.finditer(LIT, args):
                pos = m.end() + lm.start()
                if any(a <= pos < b for a, b in wrapped_spans): continue
                v = key_of(unescape(lm.group(0)[1:-1]))
                if not re.search(r'[A-Za-z]{3,}', v): continue
                # the literal must be a direct argument of this call, not of a nested call like ImVec4(...)
                before = args[:lm.start()]
                if before.count('(') - before.count(')') > 0 and not re.search(r'(?<![A-Za-z0-9_])(%s)\s*\([^()]*$' % '|'.join(UI_CALLS), before):
                    continue
                line = text.count('\n', 0, pos) + 1
                unwrapped.append((fn, line, v))
        # also: string concatenations with English words fed into these calls are not caught; see the README
    return uses, unwrapped


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    only = set(args)
    show_unused = '--unused' in sys.argv
    entries = read_tables()
    table = {}
    bad = 0
    for k, v, fn, line in entries:
        if k in table and table[k][0] != v:
            print('DUPLICATE  %s:%d  "%s"  (also %s:%d)' % (fn, line, k, table[k][1], table[k][2]))
            bad += 1
        table.setdefault(k, (v, fn, line))
        if stray_percent(v) and not stray_percent(k):
            print('PERCENT    %s:%d  "%s" -> "%s"  (write %%%% for a percent sign)' % (fn, line, k.replace('\n', '\\n')[:60], v.replace('\n', '\\n')[:90]))
            bad += 1
    uses, unwrapped = scan_sources(only)
    plural_keys = {k for k, us in uses.items() if any(u[2] == 'trn' for u in us)}
    for k, us in sorted(uses.items(), key=lambda kv: (kv[1][0][0], kv[1][0][1])):
        if only and not any(u[0] in only for u in us): continue
        if k not in table:
            fn, line, kind = us[0]
            print('MISSING    %s:%d  %s("%s")' % (fn, line, kind, k.replace('\n', '\\n')))
            bad += 1
            continue
        v = table[k][0]
        forms = v.split('|') if k in plural_keys else [v]
        if k in plural_keys and len(forms) != 3:
            print('PLURAL     %s:%d  "%s" -> "%s"' % (table[k][1], table[k][2], k, v))
            bad += 1
        for f in forms:
            if specs(f) != specs(k):
                print('FORMAT     %s:%d  "%s" -> "%s"' % (table[k][1], table[k][2], k.replace('\n', '\\n'), f.replace('\n', '\\n')))
                bad += 1
                break
    for fn, line, v in unwrapped:
        print('UNWRAPPED  %s:%d  "%s"' % (fn, line, v.replace('\n', '\\n')[:90]))
    if show_unused:
        for k, (v, fn, line) in sorted(table.items(), key=lambda kv: (kv[1][1], kv[1][2])):
            if k not in uses: print('UNUSED     %s:%d  "%s"' % (fn, line, k.replace('\n', '\\n')[:90]))
    print('== %d texts used, %d entries, %d problems, %d unwrapped' % (len(uses), len(table), bad, len(unwrapped)))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
