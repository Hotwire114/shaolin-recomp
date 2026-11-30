"""Shaolin overlay recipe: where each code module in BIN/OVER.FLD is linked.

OVER.FLD is a sector archive: a table of {u16 first sector, u16 sector count,
u32 byte size} records (the first record describes the table itself), each
member beginning with a u32 module ID. The game copies a member to its link
address and runs it there. The addresses below were established from the
members' own absolute JAL targets landing on function prologues (and, for the
two large families, confirmed live in the native build).

  make   <OVER.FLD> <out.json>   write recipe/overlays.json (addresses + hashes)
  build  <recipe> <disc-root-files> <out.json>   psxrecomp AOT profile for a build

The recipe holds addresses, sizes and SHA-256 digests only: no game bytes. The
psxrecomp profile is regenerated from the player's own disc at build time, and
every member's bytes must match the recipe's digest. A guessed address that the
game never uses costs only build time: the runtime runs native overlay code only
when live RAM matches it byte for byte.
"""
import hashlib, json, struct, sys

FAMILIES = {
    # main modules (movie decoder, title, menus, battle, story...)
    0x801A13D8: [1, 3, 4, 5, 6, 7, 8, 9],
    # stage / character modules
    0x801D9E28: [2] + list(range(10, 39)),
    # small event modules
    0x801F3000: list(range(39, 47)),
}
EXCLUDED = {0: 'file-name table (data)'}

def members(data):
    first, count, size = struct.unpack_from('<HHI', data, 0)
    if first != 1 or size % 8 or size > 2048:
        raise ValueError('OVER.FLD table is not the supported layout')
    out = []
    for i in range(size // 8):
        sector, sectors, length = struct.unpack_from('<HHI', data, i * 8)
        offset = sector * 2048
        if offset + length > len(data) or length > sectors * 2048:
            raise ValueError('OVER.FLD member outside the archive')
        out.append((offset, length))
    return out

def make(fld, out):
    data = open(fld, 'rb').read()
    table = members(data)
    recipe = {'schema': 1, 'file': 'BIN/OVER.FLD', 'archive_sha256': hashlib.sha256(data).hexdigest(),
              'members': []}
    placed = {i: base for base, idx in FAMILIES.items() for i in idx}
    for i, (offset, length) in enumerate(table):
        if i in EXCLUDED:
            continue
        body = data[offset:offset + length]
        recipe['members'].append({'index': i, 'file_offset': hex(offset), 'size': hex(length & ~3),
                                  'load_addr': hex(placed[i]), 'sha256': hashlib.sha256(body[:length & ~3]).hexdigest()})
    json.dump(recipe, open(out, 'w'), indent=1)

def build(recipe_path, out, game_id='SLES-01658', disc_sha256=''):
    recipe = json.load(open(recipe_path))
    images = []
    for m in recipe['members']:
        base = int(m['load_addr'], 16)
        # 'address'/'base' only name the extent (and cancel out in its file offset):
        # members of the same size at the same link address need distinct names.
        tag = hex(0x10000000 + int(m['file_offset'], 16))
        images.append({'method': 'fixed_address_extents', 'extents': [{
            'file': recipe['file'], 'file_offset': m['file_offset'], 'base': tag,
            'address': tag, 'size': m['size'], 'load_addr': hex(base),
            'sha256': m['sha256'], 'entries': [], 'allow_missing': True}]})
    profile = {'schema': 'psxrecomp AOT methods v1', 'game_id': game_id,
               'disc_hashes': {'sha256': disc_sha256}, 'expected_records': len(images),
               'strict_bounds': True, 'static_output': 'overlays/overlays_static.c', 'images': images}
    json.dump(profile, open(out, 'w'), indent=1)

if __name__ == '__main__':
    if sys.argv[1] == 'make': make(sys.argv[2], sys.argv[3])
    elif sys.argv[1] == 'build': build(sys.argv[2], sys.argv[3], disc_sha256=sys.argv[4] if len(sys.argv) > 4 else '')
