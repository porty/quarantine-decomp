#!/usr/bin/env python3
"""Decode Quarantine's *.ENC data files (and the MISSIL%d.IMG mission scripts).

Usage: python3 -I decode_enc.py GAME_DIR OUT_DIR

Formats (see notes/text_audio.md for full details):
  FARE.ENC, FARE0-4.ENC   text, every byte XOR 0x55.  Records start with '/' (+ a comment
                          name up to CRLF), followed by 6 double-quoted strings.  The game
                          (sub_4ff10) does NOT parse the record structure: to load record k
                          it skips k '/' bytes and then takes the next 6 "..." strings.
  PW.ENC                  468 records of 4 x u16, each u16 XOR 0x5555 (copy protection).
  GAME.ENC                plain little-endian i16 (shop prices, weapon stats).
  ENEMY.ENC               plain little-endian i16 (enemy vehicle stats per level).
  BSTOCK.ENC              plain little-endian i16 (shop stock per level).
  MISSIL0-4.IMG           NOT an image: ASCII mission parameter scripts (':' records,
                          ',' separated integers), parsed by sub_454e8.
"""
import json
import re
import struct
import sys
from pathlib import Path

GAME = Path(sys.argv[1])
OUT = Path(sys.argv[2])
OUT.mkdir(parents=True, exist_ok=True)


def rd(name):
    return (GAME / name).read_bytes()


def words(data):
    return list(struct.unpack('<%dh' % (len(data) // 2), data))


def dump(name, obj):
    (OUT / name).write_text(json.dumps(obj, indent=1, ensure_ascii=False) + '\n')


# ---------------------------------------------------------------- FARE text
FARE_ROLES = ['request', 'declined', 'accepted', 'running_late', 'arrived_on_time', 'arrived_late']
MISSION_ROLES = ['offer', 'declined', 'briefing', 'info', 'success', 'failure']

# mission type (first char of string 0) -> setup routine / HUD label (table 0x87114)
MISSION_TYPES = {
    0: ('regular fare', 'FOR HIRE'),
    1: ('hit a single target vehicle (0x9390a=-4, setup 0x45e3e)', 'HIT CAR'),
    2: ('unused (falls to default: DROP OFF)', 'DROP OFF'),
    3: ('gang job: destroy N vehicles (0x9390a=-1, spawner 0x45bc6)', 'GANG JOB'),
    4: ('unused', ''),
    5: ('bomb job: eject bomb ("E") at target (0x9390a=-3, 0x45de5)', 'BOMB JOB'),
    6: ('mad mob (sub_20d14)', 'MAD MOB!'),
    7: ('package delivery (0x9390a=-7, 0x45f96)', 'PACKAGE'),
    8: ('flying boss / hoverboy (sub_13460)', 'FLY BOSS'),
    9: ('toilets / dump-a-lump (sub_4f46c)', 'TOILETS!'),
    10: ('football players (sub_20f98)', 'FOOTBALL'),
    11: ('package variant (0x9390a=-2, 0x45d92)', 'PACKAGE'),
    12: ('zombies (sub_209e8)', 'ZOMBIES!'),
    13: ('zoo mob (sub_211dc)', 'ZOO MOB!'),
}

LEVEL_NAMES = ['OLD KEMO', 'DOWNTOWN CORE', 'THE PARKLANDS', 'THE PROJECTS', 'THE WHARF']


def hexdigit(c):
    # game: c >= 'A' ? c - 0x37 : c - 0x30
    return ord(c) - 0x37 if c >= 'A' else ord(c) - 0x30


def load_like_game(raw, k):
    """Emulate sub_4ff10: skip k bytes == 0x7a ('/'), then read 6 strings delimited by 0x77."""
    i = 0
    n = k
    while n > 0:
        j = raw.find(b'\x7a', i)
        if j < 0:
            return None
        i = j + 1
        n -= 1
    out = []
    for _ in range(6):
        a = raw.find(b'\x77', i)
        if a < 0:
            return out
        b = raw.find(b'\x77', a + 1)
        if b < 0:
            return out
        out.append(bytes(c ^ 0x55 for c in raw[a + 1:b]).decode('latin1'))
        i = b + 1
    return out


def record_names(text):
    return [seg.split('\r\n')[0].strip() for seg in text.split('/')[1:]]


def decode_fares(fname, mission, missil=None):
    raw = rd(fname)
    text = bytes(c ^ 0x55 for c in raw).decode('latin1')
    (OUT / (fname.lower().replace('.enc', '.txt'))).write_text(text)
    names = record_names(text)
    recs = []
    roles = MISSION_ROLES if mission else FARE_ROLES
    for idx, name in enumerate(names):
        k = idx + 1  # record selector value used by the game (1-based)
        strs = load_like_game(raw, k)
        seg = text.split('/')[1:][idx]
        nq = seg.count('"')
        r = {'game_index': k if not mission else -k, 'name': name}
        if nq != 12:
            r['warning'] = 'record has %d quote chars (expected 12); game reads into next record' % nq
        if mission and strs:
            code = strs[0][:2]
            mtype = hexdigit(code[0])
            msub = hexdigit(code[1])
            r['code'] = code
            r['mission_type'] = mtype
            r['mission_type_desc'], r['hud_label'] = MISSION_TYPES.get(mtype, ('?', '?'))
            r['missil_record'] = msub
            if missil is not None and msub < len(missil):
                r['missil_params'] = missil[msub]
            strs = [strs[0][2:]] + strs[1:]
        r['strings'] = {roles[i]: s for i, s in enumerate(strs)}
        recs.append(r)
    return recs


# ---------------------------------------------------------------- MISSIL%d.IMG
def parse_missil(level):
    """Emulate sub_454e8 for every record of missil<level>.img."""
    raw = rd('MISSIL%d.IMG' % level).decode('latin1')
    parts = raw.split(':')[1:]
    recs = []
    for i, p in enumerate(parts):
        nums = [int(x) for x in re.findall(r'-?\d+', p)]
        if not nums:
            recs.append({'record': i, 'empty': True})
            continue
        r = {'record': i, 'time_limit_0x938dc': nums[0], 'values_0x93140': nums[1:]}
        v = nums[1:]
        if len(v) >= 4:
            r['target_rect_x1_x2_y1_y2'] = v[0:4]
        if len(v) >= 5:
            r['payment_0x93148'] = v[4]
        if len(v) >= 6:
            r['count_0x9314a'] = v[5]
        ents = v[6:]
        if ents and len(ents) % 9 == 0:
            r['spawns'] = [dict(zip(['x', 'y', 'group', 'b66', 'angle', 'f5c', 'f5e', 'hp', 'speed'],
                                    ents[j:j + 9])) for j in range(0, len(ents), 9)]
        recs.append(r)
    return recs


missil = {lv: parse_missil(lv) for lv in range(5)}
dump('missil.json', missil)

fares = decode_fares('FARE.ENC', False)
dump('fare.json', fares)
for lv in range(5):
    dump('fare%d.json' % lv, {'level': lv, 'level_name': LEVEL_NAMES[lv],
                              'missions': decode_fares('FARE%d.ENC' % lv, True, missil[lv])})

# ---------------------------------------------------------------- PW.ENC
pw = [x ^ 0x5555 for x in struct.unpack('<%dH' % (len(rd('PW.ENC')) // 2), rd('PW.ENC'))]
pwrecs = [dict(zip(['group', 'speed_mph', 'ped_weight', 'answer'], pw[i:i + 4])) for i in range(0, len(pw), 4)]
dump('pw.json', pwrecs)
with open(OUT / 'pw.txt', 'w') as f:
    f.write('# PW.ENC copy-protection table ("FLESH RATIO FACTOR" chart from the manual).\n'
            '# record = rand() % 468; screen: "PEDESTRIAN WEIGHING <ped_weight> WITH A CAR TRAVELLING AT\n'
            '# <speed_mph>MPH"; player must type <answer> (3 digits).  group = chart block (1..7).\n')
    f.write('# idx group mph weight answer\n')
    for i, r in enumerate(pwrecs):
        f.write('%3d %d %3d %3d %03d\n' % (i, r['group'], r['speed_mph'], r['ped_weight'], r['answer']))

# ---------------------------------------------------------------- GAME.ENC
WEAPON_CATS = ['roof gun', 'hood weapon', 'missile rack', 'mine rack', 'rear/bumper', 'front machine gun']
WEAPONS = ['PUNISHER (20mm rail gun)', 'SHOTGUN (10 gauge)', 'BANSHEE (60mm rail gun)', 'SHOCKER (hover-wave amp)', '-',
           'FIRE BELCHER (gel lobber)', 'CHARBROILER (flamethrower)', 'CAN-MAN (mortar)', 'FISSION BOY (photon spinner)', '-',
           'REAPER (ballistic missile)', 'HIDE & SHRIEK (targeted missile)', 'OBLITERATOR (remote bomber)', 'SNAKE BITE (multi-target)', '-',
           'WIDOWMAKER (hover mine)', 'DEVASTATOR (matter disruptor)', 'BACK JACK (spike mines)', 'GROUND ROUND (roller mines)', '-',
           'THRASHER (circular saw)', 'BACKSTABBER (bumper charges)', '-', '-', '-',
           'MG 22 CAL (standard)', 'MG 33 CAL', 'MG 50 CAL', '-', '-']
REPAIR_ITEMS = ['GENERAL REPAIRS', '-', '-', 'DRY CELLS', 'ALKALINE BATTERIES', 'HOVER-GRID CHARGER',
                'STEEL ARMOR', 'TITANIUM ARMOR', 'PLASTISTEEL ARMOR', 'ARGON CELLS (NITRO)', '-', '-']
REPAIR_CATS = ['repairs', 'batteries (off-grid hover time)', 'armor', 'nitro']

g = words(rd('GAME.ENC'))
game = {
    'header': {'start_cash_0x93926': g[0], 'unused_w1': g[1], 'w2_0x938d2': g[2], 'w3_0x938e0': g[3],
               'w4_0x938d4': g[4],
               'note': 'w2..w4 are reset to 0 when a new game starts (0x327bc); w3 is a modulus for 0x938f0'},
    'weapons_0x925b0': [], 'repair_bay_0x91558': [],
    'per_level_0xa9174': g[173:178], 'per_level_0xa917e': g[178:183],
}
for i in range(30):
    w = g[5 + 4 * i:9 + 4 * i]
    game['weapons_0x925b0'].append({
        'index': i, 'category': WEAPON_CATS[i // 5], 'name': WEAPONS[i], 'price': w[0], 'damage': w[1],
        'max_ammo': w[2],
        'ammo_price' if i // 5 != 5 else 'rounds_per_dollar': w[3]})
for i in range(12):
    w = g[125 + 4 * i:129 + 4 * i]
    game['repair_bay_0x91558'].append({'index': i, 'category': REPAIR_CATS[i // 3], 'name': REPAIR_ITEMS[i],
                                       'price': w[0], 'unused': w[1], 'capacity': w[2], 'unit_price': w[3]})
dump('game.json', game)

# ---------------------------------------------------------------- BSTOCK.ENC
b = words(rd('BSTOCK.ENC'))
bstock = []
for lv in range(5):
    base = lv * 50
    bstock.append({'level': lv, 'level_name': LEVEL_NAMES[lv],
                   'weapon_bay_0x83c40': {WEAPON_CATS[c]: b[base + c * 5: base + c * 5 + 5] for c in range(6)},
                   'repair_bay_0x83c7c': {REPAIR_CATS[c]: b[base + 30 + c * 5: base + 30 + c * 5 + 5] for c in range(4)}})
dump('bstock.json', bstock)

# ---------------------------------------------------------------- ENEMY.ENC
e = words(rd('ENEMY.ENC'))
enemy = {
    'group_vehicle_type_0x93660 [level][group] (99 = group unused)': [e[i * 7:i * 7 + 7] for i in range(5)],
    'group_condition_0xa9188 [level][group] (3=always, 1=only while 1<=0x937be<=11, 2=otherwise)':
        [e[35 + i * 7:42 + i * 7] for i in range(5)],
    'vehicle_types_0x936a6': [dict(zip(['f0_obj3e', 'hover_height_plus25', 'f2_obj68', 'f3_obj16', 'f4_obj42'],
                                       [x if k != 1 or x <= 100 else -(x - 100) for k, x in
                                        enumerate(e[70 + i * 5:75 + i * 5])]), type=i) for i in range(25)],
    'player_damage_0xa9160 [level][10]': [e[195 + L * 10:205 + L * 10] for L in range(5)],
    'group_stats_0x8ee40 [level][group*4+variant]': [
        [dict(zip(['hp', 'speed', 'accel', 'decel', 'f4_obj5c', 'f5_obj5e', 'w6', 'w7'],
                  e[245 + L * 224 + i * 8:253 + L * 224 + i * 8]), group=i // 4, variant=i % 4)
         for i in range(28)] for L in range(5)],
}
dump('enemy.json', enemy)


# ---------------------------------------------------------------- readable dialogue dump
def write_readable():
    with open(OUT / 'fares_readable.txt', 'w') as f:
        f.write('=== FARE.ENC: %d regular passengers (picked with rand()%%80+1) ===\n\n' % len(fares))
        for r in fares:
            f.write('[%d] %s%s\n' % (r['game_index'], r['name'], ('  !! ' + r['warning']) if 'warning' in r else ''))
            for k, v in r['strings'].items():
                f.write('   %-16s %s\n' % (k + ':', v))
            f.write('\n')
        for lv in range(5):
            d = json.loads((OUT / ('fare%d.json' % lv)).read_text())
            f.write('=== FARE%d.ENC: level %d (%s) missions ===\n\n' % (lv, lv, LEVEL_NAMES[lv]))
            for r in d['missions']:
                f.write('[%d] %s  code=%s type=%d (%s) missil%d.img record %d%s\n' % (
                    r['game_index'], r['name'], r['code'], r['mission_type'], r['hud_label'], lv,
                    r['missil_record'], ('  !! ' + r['warning']) if 'warning' in r else ''))
                for k, v in r['strings'].items():
                    f.write('   %-10s %s\n' % (k + ':', v))
                f.write('\n')


write_readable()
print('wrote', sorted(p.name for p in OUT.iterdir()))
