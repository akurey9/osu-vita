import json, os, sys
here, fonts = sys.argv[1], sys.argv[2]
src = open(os.path.join(here, 'gen_lang.py'), encoding='utf-8').read()
start = src.index('# --- Arabic shaping')
end = src.index('# --- Fallback fonts')
ns = {}
exec('import json, os, re, sys, unicodedata\n' + src[start:end], ns)
names = {'ja': '日本語', 'ko': '한국어', 'zh-CN': '简体中文', 'zh-TW': '繁體中文', 'th': 'ไทย',
         'ar': ns['arabic_visual']('العربية'), 'el': 'Ελληνικά'}
font_for = {'ja': 'notosansjp-NotoSansJP.ttf', 'ko': 'notosanskr-NotoSansKR.ttf', 'zh-CN': 'notosanssc-NotoSansSC.ttf',
            'zh-TW': 'notosanstc-NotoSansTC.ttf', 'th': 'notosansthai-NotoSansThai.ttf',
            'ar': 'notosansarabic-NotoSansArabic.ttf', 'el': 'notosans-NotoSans.ttf'}
table = {}
for code, name in names.items():
    for c in name:
        table.setdefault(str(ord(c)), os.path.join(fonts, font_for[code]))
json.dump(table, open(os.path.join(here, 'fallback_base.json'), 'w', encoding='utf-8'), indent=0)
with open(os.path.join(sys.argv[3]), 'w', encoding='utf-8') as f:
    for code, name in names.items():
        f.write('%s %s\n' % (code, ''.join('\\u%04X' % ord(c) if ord(c) > 0x7f else c for c in name)))
print(len(table))
