# Makes data/lines.txt. make_lines.py <RePoE mods.json> <the trade site's stats.json> <out>
"""Makes the plugin's data/lines.txt from the RePoE export (mods.json) and the trade site's stats.json: python make_lines.py <mods.json> <stats.json> <out file>
A modifier with several lines, or whose first line is not of its first stat: the program tells only that first stat."""
import json, re, sys
mods = json.load(open(sys.argv[1], encoding='utf-8'))
site, texts, choices = {}, {}, set()
NUM = re.compile(r'[+-]?\d+(?:\.\d+)?')
shape = lambda t: NUM.sub('#', t.replace('+#', '#')).replace(' (Local)', '').replace('uses remaining', 'use remaining')
for g in json.load(open(sys.argv[2], encoding='utf-8'))['result']:
    if g['id'] not in ('explicit', 'implicit', 'enchant'): continue
    for e in g['entries']:
        if '|' in e['id']:
            if 'stat_' in e['id']: choices.add(int(e['id'].split('stat_')[1].split('|')[0]))
            continue
        if 'stat_' in e['id']: site.setdefault(int(e['id'].split('stat_')[1]), e['text'])
        texts.setdefault(shape(e['text']), e['text'])

def murmur(d, seed):
    m = 0x5bd1e995; mask = 0xffffffff; h = (seed ^ len(d)) & mask
    while len(d) >= 4:
        k = int.from_bytes(d[:4], 'little') * m & mask; k ^= k >> 24; k = k * m & mask
        h = (h * m & mask) ^ k; d = d[4:]
    if len(d) >= 3: h ^= d[2] << 16
    if len(d) >= 2: h ^= d[1] << 8
    if d: h = (h ^ d[0]) * m & mask
    h ^= h >> 13; h = h * m & mask
    return h ^ h >> 15
stat_hash = lambda keys: murmur(b''.join(murmur(k.encode(), 0xC58F1A7B).to_bytes(4, 'little') for k in keys), 0x02312233)

def plain(t):
    t = re.sub(r'\[([^\]|]+)\|([^\]]+)\]', r'\2', t)
    return re.sub(r'\[([^\]]+)\]', r'\1', t)
SHOWN = re.compile(r'\((-?\d+(?:\.\d+)?)-(-?\d+(?:\.\d+)?)\)|(?<![\w.])(\d+(?:\.\d+)?)')
SCALES = [1, 0.01, 1 / 60, 0.1, 0.001, 1 / 6000, 0.5, 10, 100]
def fits(shown, stat):
    lo, hi = stat['min'], stat['max']
    if not lo and not hi: return None
    for s in SCALES:
        for f in (s, -s):
            tol = 0.0051 if s != 1 else 1e-6
            for a, b in ((lo, hi), (hi, lo)):
                if abs(a * f - shown[0]) <= tol and abs(b * f - shown[1]) <= tol: return f
    return None

def width(stats, used, factors):
    w = [abs(stats[u]['max'] - stats[u]['min']) * abs(f) for u, f in zip(used, factors)]
    return '%.6g' % (sum(w) / len(w)) if w and max(w) > 0 else '-1'

rows, kept, unknown, ranged = [], 0, 0, []
for mid, m in mods.items():
    if not m.get('text') or not m.get('stats') or m['domain'] not in ('item', 'misc', 'flask', 'desecrated', 'tablet', 'sanctum_relic', 'crafted'): continue
    stats = m['stats']; keys = [s['id'] for s in stats]
    if keys[0] == 'local_unique_jewel_alternate_tree_version': continue   # read by itself
    left = list(range(len(stats))); lines = []; factor = {}
    for text in plain(m['text']).split('\n'):
        used = []
        def put(match):
            shown = (float(match[1]), float(match[2])) if match[1] is not None else (float(match[3]),) * 2
            for i in left:
                f = fits(shown, stats[i])
                if f is not None:
                    left.remove(i); used.append(i); factor[i] = f
                    if i > 1 and stats[i]['min'] == stats[i]['max']: return match[0]
                    if i > 1: ranged.append(mid)
                    return '{%d:%.6g}' % (i, f)
            return match[0]
        lines.append([SHOWN.sub(put, text), used, SHOWN.sub(lambda q: q[2] or q[3], text)])
    # The lines the site has as one stat are one.
    groups, i = [], 0
    while i < len(lines):
        n = 1
        for k in (1, 2, 3):
            if i + k <= len(lines) and shape('\n'.join(l[2] for l in lines[i:i + k])) in texts: n = k; break
        else:
            for u in lines[i][1] or left:
                t = site.get(stat_hash([keys[u]]))
                if t and shape(t.split('\n')[0]) == shape(lines[i][2]): n = min(t.count('\n') + 1, len(lines) - i)
            while i + n < len(lines) and n < 5 and re.match(r'[a-z ]', lines[i + n][0]) : n += 1
        part = lines[i:i + n]; i += n
        groups.append(['\n'.join(l[0] for l in part), [u for l in part for u in l[1]], '\n'.join(l[2] for l in part)])
    out = []
    for text, used, shown in groups:
        tries = [[keys[u]] for u in used] + ([[keys[u] for u in used]] if len(used) > 1 else [])
        if not used: tries = [[keys[u]] for u in left]
        if len(keys) > 1: tries.append(keys)
        good = [t for t in tries if stat_hash(t) in site]
        same = [t for t in good if shape(site[stat_hash(t)]) == shape(shown)]
        key = (same or good or [[keys[used[0]]] if used else [keys[left[0] if left else 0]]])[0]
        if not used and not same: key = [keys[left[0]]] if len(left) == 1 else ['']   # a line that shows no number may be of any stat
        chosen = next((k for k in keys if stat_hash([k]) in choices), None) if not used else None
        if chosen: key = [chosen]
        if key == [''] and shape(shown) not in texts: unknown += 1
        out.append((','.join(key), used[0] if used else (keys.index(key[0]) if key[0] in keys else -1), used[1] if len(used) > 1 else -1, width(stats, used, [factor[u] for u in used]), text.replace('\n', '\\n')))
    if len(out) == 1 and out[0][0].endswith('passive_hash'): continue
    if len(out) == 1 and out[0][0] == keys[0] and out[0][1] in (0, -1) and out[0][2] in (1, -1): continue
    if len(out) == 1 and stat_hash([keys[0]]) in site and '\n' not in m['text']: continue
    kept += 1
    rows.append('=' + mid); rows += ['%s\t%d\t%d\t%s\t%s' % r for r in out]
open(sys.argv[3], 'w', encoding='utf-8', newline='\n').write('# Modifiers with several lines, each with its stat, the places of its two values, how far apart its lowest and highest roll are (-1: the same on every copy) and its text. From the RePoE export.\n' + '\n'.join(rows) + '\n')
print('modifiers', kept, 'lines', len(rows) - kept, 'of no stat the site has', unknown, 'ranged after the second value', len(set(ranged)), sorted(set(ranged))[:60])

# A number the export has only as text ("7% increased ...") may be another in the game by now: it becomes the item's own value.
import re, json, sys
mods = json.load(open(sys.argv[1], encoding='utf-8')); rows = open(sys.argv[3], encoding='utf-8', newline='').read().split('\n'); mod = None; changed = 0
for n, row in enumerate(rows):
    if row.startswith('='): mod = mods.get(row[1:].strip()); continue
    p = row.rstrip('\r').split('\t')
    if not mod or len(p) < 5: continue
    if p[4].startswith('Requires no charge to use') and any(s['id'] == 'unique_local_flask_uses_no_charges' for s in mod['stats']): p[0] = 'unique_local_flask_uses_no_charges'
    first = int(p[1])
    if '{' not in p[4] and 0 <= first < len(mod['stats']):
        s = mod['stats'][first]
        same = [m for m in re.finditer(r'(?<![\w.])\d+(?:\.\d+)?(?![\w.]*\d)', p[4]) if s['min'] == s['max'] and float(m[0]) == abs(s['min'])]
        if len(same) == 1 and s['min']:
            m = same[0]; minus = s['min'] < 0
            if not (minus and m.start() and p[4][m.start() - 1] == '-'):
                p[4] = p[4][:m.start()] + '{%d:%s}' % (first, '-1' if minus else '1') + p[4][m.end():]; changed += 1
    rows[n] = '\t'.join(p)
open(sys.argv[3], 'w', encoding='utf-8', newline='').write('\n'.join(rows)); print('numbers of the text taken from the item:', changed)
