"""Every registered launcher app must have native 20px title glyphs and a unique 17x17 icon."""
from pathlib import Path
import re

root=Path(__file__).resolve().parents[1]
TR_RE=re.compile(r'PASSPORT_TR\(\s*"((?:\\.|[^"\\])*)"\s*,\s*"((?:\\.|[^"\\])*)"\s*\)')

def expand_locale(text, idx):
    return TR_RE.sub(lambda m: f'"{m.group(idx)}"', text)

registry=(root/'main/launcher/app_registry.cc').read_text(encoding='utf-8')
array=registry.split('const passport_app_t *s_apps[] = {',1)[1].split('};',1)[0]
registered=re.findall(r'&g_(\w+)_app',array)

LOCALES=(
    ('zh-CN', 1, 'main/fonts/ui_font_20.c', 'main/fonts/buddy_font_16.c', '曜石工坊'),
    ('zh-TW', 2, 'main/fonts/zh_tw/ui_font_20.c', 'main/fonts/zh_tw/buddy_font_16.c', '曜石工坊'),
)

for locale, idx, ui20_rel, buddy16_rel, studio_name in LOCALES:
    glyphs={chr(int(c,16)) for c in re.findall(r'/\* U\+([0-9A-Fa-f]{4,6})',(root/ui20_rel).read_text(encoding='utf-8'))}
    apps={}
    for path in (root/'main').rglob('*.cc'):
        source=expand_locale(path.read_text(encoding='utf-8'), idx)
        for match in re.finditer(r'const passport_app_t g_(\w+)_app\s*=\s*\{([\s\S]+?)\};',source):
            name=re.search(r'\.name\s*=\s*"([^"]+)"',match[2])
            if name:
                visible=bool(re.search(r'\.in_launcher\s*=\s*true',match[2]))
                apps[match[1]]=(name[1],visible)
    for key in registered:
        assert key in apps,f'{locale}: {key} has no app title'
        if not apps[key][1]:
            continue
        missing=set(apps[key][0])-glyphs
        assert not missing,(locale,apps[key][0],'missing 20px glyphs',''.join(sorted(missing)))

    portrait_c=expand_locale((root/'main/ui/ui_portrait.c').read_text(encoding='utf-8'), idx)
    theme_names=re.findall(r'case UI_THEME_(\w+):\s*return\s*"([^"]+)"',portrait_c)
    assert any(k=='STUDIO' and v==studio_name for k,v in theme_names),f'{locale}: Studio theme name missing'
    buddy_glyphs={chr(int(c,16)) for c in re.findall(r'/\* U\+([0-9A-Fa-f]{4,6})',(root/buddy16_rel).read_text(encoding='utf-8'))}
    for k,v in theme_names:
        missing_16=set(v)-buddy_glyphs
        assert not missing_16,(locale,k,v,'missing 16px glyphs',''.join(sorted(missing_16)))

launcher=(root/'main/launcher/launcher.cc').read_text(encoding='utf-8')
glyph_block=launcher.split('kIconGlyphs[] = {',1)[1].split('};',1)[0]
icons={}
for match in re.finditer(r'\{(APP_ID_\w+)\s*,\s*\{([\s\S]*?)\}\}',glyph_block):
    rows=tuple(re.findall(r'"([^"]*)"',match[2]))
    assert len(rows)==17,(match[1],len(rows))
    assert all(len(r)==17 and set(r)<={'.','#'} for r in rows),(match[1],'bad row shape/chars')
    assert any('#' in r for r in rows),(match[1],'empty icon')
    icons[match[1]]=rows
for key in registered:
    if not apps[key][1]:
        continue
    app_id=f'APP_ID_{key.upper()}'
    assert app_id in icons,f'{app_id} missing from kIconGlyphs'
assert len(set(icons.values()))==len(icons),'duplicate launcher icons in kIconGlyphs'

# Soft themes draw the same apps as a grid: each needs a tile, a glyph and a name that fits its cell.
grid=(root/'main/launcher/launcher_grid.h').read_text(encoding='utf-8')
soft_glyphs={int(c,16) for c in re.findall(r'/\* U\+([0-9A-Fa-f]{4,6})',(root/'main/fonts/ui_soft_icons.c').read_text(encoding='utf-8'))}
assert 0xE464 in soft_glyphs,'fallback tile icon missing'
for locale, idx, _, buddy16_rel, _ in LOCALES:
    font16={chr(int(c,16)) for c in re.findall(r'/\* U\+([0-9A-Fa-f]{4,6})',(root/buddy16_rel).read_text(encoding='utf-8'))}
    tiles={m[1]:(int(m[2],16),m[3]) for m in re.finditer(r'\{(APP_ID_\w+), "\\u([0-9A-F]{4})", 0x\w+, 0x\w+, "([^"]+)"\}',expand_locale(grid,idx))}
    for key in registered:
        if not apps[key][1]: continue
        tile=tiles.get(f'APP_ID_{key.upper()}')
        assert tile,(locale,key,'missing from the soft app grid')
        assert tile[0] in soft_glyphs,(locale,key,'grid icon glyph missing')
        assert not set(tile[1])-font16,(locale,key,'grid name glyph missing')
        assert sum(1 if ord(c)<128 else 2 for c in tile[1])<=8,(locale,key,'grid name too wide')
    assert len({icon for icon,_ in tiles.values()})==len(tiles),'duplicate grid icons'

palette_h=(root/'main/ui/ui_palette.h').read_text(encoding='utf-8')
assert 'UI_THEME_STUDIO' in palette_h,'UI_THEME_STUDIO missing from ui_palette.h'
pixel_c=(root/'main/ui/ui_pixel.c').read_text(encoding='utf-8')
theme_enum=re.findall(r'UI_THEME_(\w+)\s*=\s*(\d+)',palette_h)
for name,_ in theme_enum:
    assert f'[UI_THEME_{name}]' in pixel_c,f'UI_THEME_{name} palette missing'

print(f'Launcher: all {sum(visible for _,visible in apps.values())} registered titles have native 20px glyphs and unique 17x17 icons ({len(theme_enum)} themes, {len(LOCALES)} locales verified): PASS')
