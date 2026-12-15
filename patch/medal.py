"""Turn the Star Medal into an Archipelago medal: its gold rim stays, its star becomes Archipelago's six discs.
Made on the player's PC from their own game. Usage: medal.py SM3DL-EUR.cxi OUTPUT_ROMFS_FOLDER"""
import math
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from romfs import load, narc, yaz  # noqa: E402

MEDALS = 'CoinCollect', 'CoinCollectEmpty'  # the second one: already collected
STRIDE = 28  # position and normal (3 floats each), colour (4 bytes)
PLATE, TOP, SCALE, SIDES = 9.13, 15.5, 0.205, 18

# Archipelago's logo, in its own 512x512 picture: centre, colour, and the discs that lie over this one
DISCS = {'red': ((256, 101), (250, 28, 14), ('yellow', 'green')), 'yellow': ((111, 183), (255, 206, 10), ('blue',)),
         'green': ((401, 183), (62, 207, 12), ('purple',)), 'blue': ((111, 325), (86, 162, 246), ('orange',)),
         'purple': ((401, 325), (176, 92, 226), ('orange',)), 'orange': ((256, 411), (255, 132, 22), ())}
RADIUS, GAP = 100, 24


def outline(name):
    """a disc's edge, with the bites the discs over it take out, around a point inside it"""
    (cx, cy), _, over = DISCS[name]
    # away from what covers it, so that every edge point can be seen from there
    px = cx + sum(cx - DISCS[o][0][0] for o in over) * 0.2
    py = cy + sum(cy - DISCS[o][0][1] for o in over) * 0.2
    inside = lambda x, y: math.hypot(x - cx, y - cy) <= RADIUS and \
        all(math.hypot(x - DISCS[o][0][0], y - DISCS[o][0][1]) > RADIUS + GAP for o in over)
    points = []
    for i in range(SIDES):
        a, r = math.tau * i / SIDES, 0
        while inside(px + math.cos(a) * r, py + math.sin(a) * r):
            r += 0.5
        points.append((px + math.cos(a) * r, py + math.sin(a) * r))
    return (px, py), points


def logo_mesh():
    """vertices and triangles of the plate and the discs, on both faces"""
    vertices, triangles = [], []

    def add(x, y, z, normal, colour):
        length = math.sqrt(sum(n * n for n in normal)) or 1
        vertices.append(struct.pack('<6f4B', x, y, z, *(n / length for n in normal), *colour, 255))
        return len(vertices) - 1

    def triangle(a, b, c, side):
        triangles.extend((a, b, c) if side > 0 else (a, c, b))

    for side in (1, -1):
        # the plate, which the game's medal has too
        middle = add(0, 0, side * PLATE, (0, 0, side), (250, 246, 232))
        ring = [add(61.4 * math.cos(math.tau * i / 8), 61.4 * math.sin(math.tau * i / 8), side * PLATE, (0, 0, side),
                    (206, 190, 150)) for i in range(8)]
        for i in range(8):
            triangle(middle, ring[i], ring[(i + 1) % 8], side)
        for name, (_, colour, _) in DISCS.items():
            # to the medal's axes: y goes up, and the back is mirrored so that it reads the same
            place = lambda p: ((p[0] - 256) * SCALE * side, (256 - p[1]) * SCALE)
            centre, edge = outline(name)
            centre, edge = place(centre), [place(p) for p in edge]
            dark = tuple(c * 5 // 9 for c in colour)
            top = add(*centre, side * TOP, (0, 0, side), colour)
            away = [(x - centre[0], y - centre[1]) for x, y in edge]
            rim = [add(x, y, side * (TOP - 1.2), (dx * 0.03, dy * 0.03, side), colour) for (x, y), (dx, dy) in zip(edge, away)]
            high = [add(x, y, side * (TOP - 1.2), (dx, dy, 0), dark) for (x, y), (dx, dy) in zip(edge, away)]
            low = [add(x, y, side * PLATE, (dx, dy, 0), dark) for (x, y), (dx, dy) in zip(edge, away)]
            for i in range(SIDES):
                j = (i + 1) % SIDES
                # y was flipped, so the edge runs clockwise on the front, and the back's mirror turns it once more
                triangle(top, rim[j], rim[i], 1)
                triangle(high[i], high[j], low[i], 1)
                triangle(high[j], low[j], low[i], 1)
    # make every triangle face outwards, whichever way it was listed
    for t in range(0, len(triangles), 3):
        a, b, c = (struct.unpack_from('<6f', vertices[i]) for i in triangles[t:t + 3])
        u, w = [b[k] - a[k] for k in range(3)], [c[k] - a[k] for k in range(3)]
        cross = (u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0])
        if sum(cross[k] * (a[3 + k] + b[3 + k] + c[3 + k]) for k in range(3)) < 0:
            triangles[t + 1], triangles[t + 2] = triangles[t + 2], triangles[t + 1]
    return vertices, triangles


def medal(model):
    """the model with the logo for a star: CoinCollect has its plate in a mesh of its own, the collected one doesn't"""
    data = bytearray(model)
    u32 = lambda at: struct.unpack_from('<I', data, at)[0]
    put = lambda at, value: struct.pack_into('<I', data, at, value)
    target = lambda at: at + u32(at)  # pointers are relative to themselves
    unexpected = SystemExit('The Star Medal model is not the expected one.')

    def append(blob):
        data.extend(bytes(-len(data) % 16))
        data.extend(blob)
        return len(data) - len(blob)

    shapes, at = [], -1
    while (at := data.find(b'SOBJ', at + 1)) > 0:
        if u32(at - 4) == 0x10000001:
            # its index stream (type, mode, length, pointer) and its vertices
            shapes.append((target(target(at + 44)) + 60, target(target(at + 56))))
    if len(shapes) not in (1, 2) or any(u32(vertices + 36) != STRIDE for _, vertices in shapes):
        raise unexpected

    # the body without its star: the triangles near the middle
    index, stream = shapes[0]
    if u32(index) != 0x1403:
        raise unexpected
    old = data[target(stream + 24):][:u32(stream + 20)]
    indices = struct.unpack_from(f'<{u32(index + 8) // 2}H', data, target(index + 12))
    near = lambda i: math.hypot(*struct.unpack_from('<2f', old, i * STRIDE)) < 50
    kept = [i for t in range(0, len(indices), 3) if not all(map(near, indices[t:t + 3])) for i in indices[t:t + 3]]
    struct.pack_into(f'<{len(kept)}H', data, target(index + 12), *kept)
    put(index + 8, len(kept) * 2)

    # the logo: instead of the plate, or after the body
    vertices, triangles = logo_mesh()
    blob = b''.join(vertices)
    if len(shapes) == 2:
        index, stream = shapes[1]
    else:
        triangles = kept + [i + len(old) // STRIDE for i in triangles]
        blob = bytes(old) + blob
    place = append(blob)
    put(stream + 20, len(blob))
    put(stream + 24, place - (stream + 24))
    place = append(struct.pack(f'<{len(triangles)}H', *triangles))
    put(index, 0x1403)
    put(index + 8, len(triangles) * 2)
    put(index + 12, place - (index + 12))

    if len(shapes) == 2:
        # The plate's material tints everything yellow. Its colours become: the mesh's, times the shine plus a half.
        step = data.rfind(struct.pack('<I', 0x804F00D0))  # the third colour step of the last material
        if step < 0 or u32(step - 28) != 0x804F00C8 or u32(step + 8) & 0xFFFF != 9:
            raise unexpected
        put(step - 12, 1)                                  # the shine: twice, not four times
        put(step - 8, 5)                                   # constant 5, a half
        put(step - 4, u32(step - 4) & 0xFFFFF000 | 0x0EF)  # (previous + constant) * vertex colour
    data.extend(bytes(-len(data) % 128))
    image = data.rfind(b'IMAG', 0, len(model))
    put(12, len(data))
    put(image + 4, u32(image + 4) + len(data) - len(model))
    return bytes(data)


def replace(archive, name, content):
    """the archive with one file changed: the new one goes at the end"""
    files = narc(archive)
    old = files[name]
    out = bytearray(archive)
    table = out.find(b'BTAF')
    start = out.find(b'GMIF') + 8
    number = next(i for i in range(len(files))
                  if bytes(out[start + struct.unpack_from('<I', out, table + 12 + i * 8)[0]:][:len(old)]) == old)
    out.extend(bytes(-len(out) % 128))
    struct.pack_into('<II', out, table + 12 + number * 8, len(out) - start, len(out) - start + len(content))
    out.extend(content)
    struct.pack_into('<I', out, start - 4, len(out) - start + 8)
    struct.pack_into('<I', out, 8, len(out))
    return bytes(out)


def yaz_store(raw):
    """Yaz0 that only copies: a flag byte, then eight bytes as they are"""
    out = bytearray(b'Yaz0' + struct.pack('>I', len(raw)) + bytes(8))
    for i in range(0, len(raw), 8):
        out += b'\xff' + raw[i:i + 8]
    return bytes(out)


def main(rom, folder):
    file, files = load(rom)
    for name in MEDALS:
        offset, size = files[f'ObjectData/{name}.szs']
        file.seek(offset)
        archive = yaz(file.read(size))
        changed = replace(archive, name + '.bcmdl', medal(narc(archive)[name + '.bcmdl']))
        assert yaz(yaz_store(changed)) == changed and set(narc(changed)) == set(narc(archive))
        path = Path(folder) / 'ObjectData' / f'{name}.szs'
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(yaz_store(changed))
    print('Archipelago medals:', folder)


if __name__ == '__main__':
    main(*sys.argv[1:])
