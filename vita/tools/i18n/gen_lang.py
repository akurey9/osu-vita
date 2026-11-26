"""Builds assets/lang/<code>.json from tr_<code>.txt ("<n>|<translation>", n = the line of strings.json).

Checks each translation keeps the English text's button placeholders ({cross}, ...) and numbers, and (unless
--no-glyph-check) that the UI font has every character. Arabic is shaped here (contextual letter forms from
Unicode's presentation forms, lam-alef ligatures) and put in visual (right-to-left) order, since the game draws
text left to right without a shaping engine. Also writes fallback.json: the characters Nunito lacks, with the
Noto font to bake each from (tools/bake_font.py).

Usage: python -I gen_lang.py [--no-glyph-check] [--fonts <dir with the Noto fonts>] <code>...
"""
import json, os, re, sys, unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))
VITA = os.path.join(HERE, '..', '..')
OUT = os.path.join(VITA, 'assets', 'lang')
os.makedirs(OUT, exist_ok=True)
english = json.load(open(os.path.join(HERE, 'strings.json'), encoding='utf-8'))

# --- Arabic shaping -----------------------------------------------------------------------------------------
FORMS = {}       # letter -> {'isolated': c, 'final': c, 'initial': c, 'medial': c}
LAM_ALEF = {}    # alef -> {'isolated': c, 'final': c}
for cp in list(range(0xFE70, 0xFEFD)) + list(range(0xFB50, 0xFE00)):
    d = unicodedata.decomposition(chr(cp))
    m = re.match(r'<(isolated|final|initial|medial)> (.+)', d)
    if not m:
        continue
    form, parts = m.group(1), [chr(int(x, 16)) for x in m.group(2).split()]
    if len(parts) == 1:
        FORMS.setdefault(parts[0], {}).setdefault(form, chr(cp))
    elif len(parts) == 2 and parts[0] == 'ل' and parts[1] in 'آأإا':  # lam-alef only
        LAM_ALEF.setdefault(parts[1], {}).setdefault(form, chr(cp))
HARAKAT = re.compile('[ً-ْٰ]')


def dual(c):  # joins on both sides (has initial/medial forms)
    f = FORMS.get(c)
    return bool(f and 'initial' in f and 'medial' in f)


def shape(word):
    word = HARAKAT.sub('', word)
    out = []
    i = 0
    while i < len(word):
        c = word[i]
        prev = word[i - 1] if i > 0 else ''
        joins_prev = c in FORMS and prev and dual(prev)
        if c == 'ل' and i + 1 < len(word) and word[i + 1] in LAM_ALEF:
            lig = LAM_ALEF[word[i + 1]]
            out.append(lig['final'] if joins_prev and 'final' in lig else lig['isolated'])
            i += 2
            continue
        if c not in FORMS:
            out.append(c)
            i += 1
            continue
        nxt = word[i + 1] if i + 1 < len(word) else ''
        joins_next = dual(c) and nxt in FORMS
        f = FORMS[c]
        form = ('medial' if joins_prev and joins_next else 'final' if joins_prev else 'initial' if joins_next else 'isolated')
        out.append(f.get(form) or f.get('isolated') or c)
        i += 1
    return ''.join(out)


ARABIC = re.compile('[؀-ۿ]+')
MIRROR = {'(': ')', ')': '(', '[': ']', ']': '[', '«': '»', '»': '«'}


def arabic_visual(text):
    text = text.replace('?', '؟')
    tokens = re.findall(r'\{[a-z]+\}|[A-Za-z0-9][A-Za-z0-9._:/\-]*|[؀-ۿ]+|\s+|.', text)
    kinds = ['R' if ARABIC.fullmatch(t) else 'L' if re.match(r'[A-Za-z0-9{]', t) else 'N' for t in tokens]
    # Neutrals between two left-to-right tokens are left-to-right; other neutrals follow the paragraph (RTL).
    for i, k in enumerate(kinds):
        if k != 'N':
            continue
        a = next((kinds[j] for j in range(i - 1, -1, -1) if kinds[j] != 'N'), 'R')
        b = next((kinds[j] for j in range(i + 1, len(kinds)) if kinds[j] != 'N'), 'R')
        kinds[i] = 'L' if a == 'L' and b == 'L' else 'R'
    runs = []
    for t, k in zip(tokens, kinds):
        if runs and runs[-1][0] == k:
            runs[-1][1].append(t)
        else:
            runs.append((k, [t]))
    out = []
    for k, ts in reversed(runs):
        if k == 'L':
            out.append(''.join(ts))
        else:
            out.append(''.join(shape(t)[::-1] if ARABIC.fullmatch(t) else ''.join(MIRROR.get(c, c) for c in t)
                               for t in reversed(ts)))
    return ''.join(out)


# --- Fallback fonts for characters Nunito lacks --------------------------------------------------------------
NOTO = {
    'sc': 'notosanssc-NotoSansSC.ttf', 'tc': 'notosanstc-NotoSansTC.ttf', 'jp': 'notosansjp-NotoSansJP.ttf',
    'kr': 'notosanskr-NotoSansKR.ttf', 'th': 'notosansthai-NotoSansThai.ttf', 'ar': 'notosansarabic-NotoSansArabic.ttf',
    'el': 'notosans-NotoSans.ttf',
}


def script_font(cp, used_in):
    if 0xAC00 <= cp <= 0xD7AF or 0x1100 <= cp <= 0x11FF or 0x3130 <= cp <= 0x318F:
        return 'kr'
    if 0x3040 <= cp <= 0x30FF or 0x31F0 <= cp <= 0x31FF:
        return 'jp'
    if 0x0E00 <= cp <= 0x0E7F:
        return 'th'
    if 0x0600 <= cp <= 0x06FF or 0xFB50 <= cp <= 0xFEFF:
        return 'ar'
    if 0x0370 <= cp <= 0x03FF:
        return 'el'
    # Han and CJK punctuation: the language that uses it first, Japanese, then Traditional, then Simplified.
    if 'ja' in used_in:
        return 'jp'
    if 'zh-TW' in used_in:
        return 'tc'
    if 'zh-CN' in used_in:
        return 'sc'
    return 'kr' if 'ko' in used_in else None


args = sys.argv[1:]
check_glyphs = '--no-glyph-check' not in args
args = [a for a in args if a != '--no-glyph-check']
fonts_dir = ''
if '--fonts' in args:
    i = args.index('--fonts')
    fonts_dir = args[i + 1]
    del args[i:i + 2]

font = json.load(open(os.path.join(VITA, 'assets', 'fonts', 'nunito-21.json'), encoding='utf-8'))
glyphs = {int(k) for k in font['glyphs'].keys()}
base_font = os.path.join(VITA, '..', 'assets', 'fonts', 'nunito-medium.ttf')

ok = True
used = {}  # codepoint -> languages
for code in args:
    table = {}
    seen = set()
    for raw in open(os.path.join(HERE, 'tr_%s.txt' % code), encoding='utf-8').read().split('\n'):
        raw = raw.replace('\r', '')
        if not raw.strip():
            continue
        n, _, text = raw.partition('|')
        i = int(n) - 1
        if i in seen:
            print(code, 'duplicate', n); ok = False
        seen.add(i)
        src = english[i]
        if src.endswith(' ') and not text.endswith(' ') and not text.endswith('：'):
            text += ' '
        if sorted(re.findall(r'\{\w+\}', src)) != sorted(re.findall(r'\{\w+\}', text)):
            print(code, n, 'tokens differ:', src, '=>', text); ok = False
        if sorted(re.findall(r'\d+', src)) != sorted(re.findall(r'\d+', text)):
            print(code, n, 'numbers differ:', src, '=>', text); ok = False
        if code == 'ar':
            text = arabic_visual(text)
        for c in text:
            used.setdefault(ord(c), set()).add(code)
        missing = sorted({c for c in text if ord(c) not in glyphs and c not in '\n'})
        if check_glyphs and missing:
            print(code, n, 'glyphs not in the font:', ''.join(missing)); ok = False
        if text != src:
            table[src] = text
    json.dump(table, open(os.path.join(OUT, code + '.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=1, sort_keys=True)
    print(code, len(table), 'translations,', len(english) - len(seen), 'left English')

if fonts_dir:
    # Per language: the characters Nunito lacks, each from that language's Noto font (Han characters from the
    # Japanese, Traditional or Simplified Chinese font as the language needs). fallback_<code>.json.
    from PIL import ImageFont
    nunito = ImageFont.truetype(base_font, 28)
    notdef = bytes(nunito.getmask(''))
    for f in os.listdir(HERE):
        if f.startswith('fallback'):
            os.remove(os.path.join(HERE, f))
    per_lang = {}
    for cp, langs in sorted(used.items()):
        greek = 0x0370 <= cp < 0x0400
        if bytes(nunito.getmask(chr(cp))) != notdef and not greek:
            continue
        for code in langs:
            key = script_font(cp, {code})
            if key:
                per_lang.setdefault(code, {})[str(cp)] = os.path.join(fonts_dir, NOTO[key])
    for code, table in per_lang.items():
        json.dump(table, open(os.path.join(HERE, 'fallback_%s.json' % code), 'w', encoding='utf-8'), indent=0)
        print('fallback', code, len(table))
print('OK' if ok else 'PROBLEMS')
