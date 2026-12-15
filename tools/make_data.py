"""Generate worlds/sm3dl/data.py from the game's own course list and stage files.
Usage: make_data.py SM3DL-EUR.cxi"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'patch'))
from romfs import byml, load, narc, yaz  # noqa: E402

file, files = load(sys.argv[1])


def read(path):
    file.seek(files[path][0])
    return narc(yaz(file.read(files[path][1])))


POWERS = {'FireFlower': 'Fire Flower', 'SuperLeafSpecial': 'Statue Leaf', 'SuperLeaf': 'Super Leaf',
          'BoomerangFlower': 'Boomerang Flower', 'SuperStar': 'Super Star'}
rows = []
number = {}
for w, world in enumerate(byml(read('ObjectData/GameSystemDataTable.szs')['CourseList.byml'])['Worlds']):
    label = str(min(w, 7) + 1) if w < 9 else f'S{w - 8}'
    extra = 0
    for c, course in enumerate(world['Course']):
        kind = course['Type']
        if 'Stage' not in course:
            continue
        index = w * 8 + c
        gate = course.get('CollectCoinNum', 0)
        if kind in ('KinopioHousePresent', 'KinopioHouseAlbum', 'MysteryBox'):
            extra += 1
            what = 'Mystery Box' if kind == 'MysteryBox' else 'Toad House'
            rows.append((index, min(w, 7) if w < 9 else w, f'{label} {what}', gate, 'visit', 0, 0, 0, ()))
            continue
        if kind == 'Championship':
            continue  # S8-Crown needs five stars on the file: everything, as both brothers
        info = byml(read(f"StageData/{course['Stage']}Map{course['Scenario']}.szs")['StageData.byml'])['AllInfos']
        names = [o['name'] for group in info.values() for o in group]
        if kind == 'Normal':
            number[label] = number.get(label, 0) + 1
            name = f'{label}-{number[label]}'
        elif w in (7, 8):
            name = f'{label}-Castle {w - 6}'
        else:
            name = f"{label}-{'Airship' if kind == 'KoopaBattleShip' else 'Castle'}"
        powers = set()
        for n in names:
            if 'Bros' in n or 'Step' in n:
                continue
            for key, power in POWERS.items():
                if key in n:
                    powers.add(power)
                    break
            if 'TailLift' in n or 'TailUpLift' in n:
                powers.add('Super Leaf')
        rows.append((index, min(w, 7) if w < 9 else w, name, gate, 'course', int(any(n.startswith('PoleGoal') for n in names)),
                     int('RestartObj' in names), int('DokanWorldWarp' in names), tuple(sorted(powers))))

assert len({r[2] for r in rows}) == len(rows), 'course names must be unique'
out = ['"""Courses, generated from the game by make_data.py. Do not edit."""',
       '# index in the game, world (0-7: Worlds 1-8, 9-16: Special Worlds 1-8), name, Star Medal gate, type,',
       '# goal pole, checkpoint flag, warp pipe (secret exit), power-ups placed in the course', 'COURSES = [']
out += [f'    {r!r},' for r in rows] + [']', '']
Path(__file__).resolve().parents[1].joinpath('worlds/sm3dl/data.py').write_text('\n'.join(out), encoding='utf-8', newline='\n')
print(len(rows), 'courses')
