"""Build an SA automobile clump from the converted PS2 body and wheel anchors.

Leeds assigns wheels from a shared library at runtime. SA clones a wheel atomic
from the right front frame and requires an embedded collision extension.
The PS2 wheel mesh replaces the donor geometry. The donor supplies SA frame metadata and collision.
"""
import struct
from vcs_model_assets import chunks, rw_chunk

def children(data,parent):
    return list(chunks(data,parent[1],parent[2]))

def raw(data,part):
    return data[part[1]-12:part[2]]

class FrameList:
    """Read attachments independently of optional light and camera chunks."""
    def __init__(self,b):
        top=list(chunks(b,12,len(b)))
        if [p[0] for p in top[:3]]!=[1,14,26] or top[-1][0]!=3:
            raise ValueError('unrecognized vehicle clump')
        frames=children(b,top[1])
        base=frames[0][1]
        count,=struct.unpack_from('<I',b,base)
        if frames[0][2]-base!=4+56*count or len(frames)!=count+1:
            raise ValueError('Invalid vehicle frame list')
        self.records=[bytearray(b[base+4+i*56:base+60+i*56]) for i in range(count)]
        self.extensions=[raw(b,p) for p in frames[1:]]
        self.names=[next((b[i:j].split(b'\0')[0].decode('ascii').lower() for k,i,j in children(b,p)
                         if k==0x253f2fe),'') for p in frames[1:]]

class Rig(FrameList):
    def __init__(self,b):
        super().__init__(b)
        top=list(chunks(b,12,len(b)))
        self.geometry=[raw(b,p) for p in children(b,top[2])[1:]]
        self.parts=[]
        for part in top[3:-1]:
            if part[0]!=20:raise ValueError('unexpected vehicle atomic')
            f,g=struct.unpack_from('<II',b,part[1]+12)
            if f>=len(self.records) or g>=len(self.geometry):raise ValueError('invalid frame/geometry')
            self.parts.append((f,g,raw(b,part)))
        self.extension=raw(b,top[-1])
    def serialize(self):
        return rw_chunk(16,
            rw_chunk(1,struct.pack('<III',len(self.parts),0,0))+
            rw_chunk(14,rw_chunk(1,struct.pack('<I',len(self.records))+b''.join(self.records))+b''.join(self.extensions))+
            rw_chunk(26,rw_chunk(1,struct.pack('<I',len(self.geometry)))+b''.join(self.geometry))+
            b''.join(atom for _,_,atom in self.parts)+self.extension)

def resident_wheel(game, model, converter, workspace):
    """Export LOD 0 of a GAME.DTZ simple model with the same PS2 converter as the body."""
    import subprocess
    import tempfile
    from pathlib import Path
    from vcs_model_assets import vehicle_native_raster, vehicle_material_textures

    data = game.data
    def word(offset):
        return struct.unpack_from('<I', data, offset)[0]

    base = game.model(model)
    if not base or data[base + 16] != 1 or not data[base + 56]:
        raise ValueError(f'Expected a resident wheel model at {model}')
    atomic = word(word(base + 40))
    if not atomic or data[atomic] != 1:
        raise ValueError('Missing wheel atomic')
    geometry = word(atomic + 20)
    materials, count = struct.unpack_from('<II', data, geometry + 12)
    reloc, n = struct.unpack_from('<II', data, 16)
    if data[:4] != b'GATG':
        raise ValueError('Invalid GAME.DTZ image')
    if not 0 < count <= 128 or reloc + 4 * n != len(data):
        raise ValueError('Invalid material or relocation table')
    # Preserve resident offsets in an isolated scratch chunk. LoadSimple
    # expects an array of atomic pointers and texture names, whereas the
    # resident structs point to live RslTexture records.
    chunk = bytearray(data)
    chunk[:4] = b'ldm\0'
    struct.pack_into('<H', chunk, 30, 1)
    struct.pack_into('<I', chunk, 32, atomic)
    if 32 not in memoryview(data)[reloc:].cast('I'):
        chunk.extend(struct.pack('<I', 32))
        struct.pack_into('<I', chunk, 20, n + 1)
        struct.pack_into('<I', chunk, 8, len(chunk))
    textures = {}
    for j in range(count):
        mat = word(materials + 4 * j)
        texture = word(mat)
        if not texture:
            continue
        name = data[texture + 16:texture + 48].split(b'\0')[0].decode('ascii').lower()
        if not name or len(name) >= 32:
            raise ValueError('Invalid wheel texture name')
        struct.pack_into('<I', chunk, mat, texture + 16)
        if name not in textures:
            textures[name] = vehicle_native_raster(data, name, texture)
    with tempfile.TemporaryDirectory(dir=workspace) as temp:
        path = Path(temp)
        (path / 'wheel.mdl').write_bytes(chunk)
        subprocess.run([str(converter), '-v', '36003', 'wheel.mdl', 'wheel.dff'],
                       cwd=path, check=True, timeout=30, capture_output=True)
        model_data = (path / 'wheel.dff').read_bytes()
    rig = Rig(model_data)
    if len(rig.parts) != 1 or vehicle_material_textures(model_data) != textures.keys():
        raise ValueError('Incomplete wheel export')
    return rig.geometry[rig.parts[0][1]], textures


def scaled_wheel(mesh, scale):
    """Bake the PS2 model's wheel scale into the SA atomic, including its bounding sphere."""
    import math
    data = bytearray(mesh)
    kind, start, end = next(iter(chunks(data, 12, len(data))))
    flags, triangles, vertices, morphs = struct.unpack_from('<4I', data, start)
    if kind != 1 or morphs != 1 or flags & 0x1000000 or not 0 < scale < 10 or not vertices:
        raise ValueError('Unsupported wheel geometry')
    offset = start + 16 + vertices * (4 * bool(flags & 8) + 8 * ((flags >> 16) & 255)) + triangles * 8
    if offset + 24 + vertices * 12 > end or not struct.unpack_from('<I', data, offset + 16)[0]:
        raise ValueError('Missing wheel morph target')
    for pos, count in ((offset, 4), (offset + 24, vertices * 3)):
        coords = memoryview(data)[pos:pos + 4 * count].cast('f')
        for i, value in enumerate(coords):
            if not math.isfinite(value):
                raise ValueError('Invalid wheel vertex')
            coords[i] = value * scale
    return bytes(data)

def bind_forks(ps, sa):
    """Rebase the Leeds fork atomic onto the moving SA collision frame."""
    if 'forks1' not in ps.names or 'misc_a' not in sa.names:
        return
    fork = ps.names.index('forks1')
    frame = sa.names.index('misc_a')
    # Align the body to the donor suspension. Moving the whole chassis
    # dummy would also translate the fork a second time at render time.
    wheels = ['wheel_' + side + end + '_dummy' for side in 'lr' for end in 'fb']
    def height(rig, name):
        return struct.unpack_from('<f', rig.records[rig.names.index(name)], 44)[0]
    dz = sum(height(sa, w) - height(ps, w) for w in wheels) / len(wheels)
    for i, record in enumerate(ps.records):
        parent, = struct.unpack_from('<i', record, 48)
        if i != fork and parent in (0, ps.names.index('chassis_dummy')) and ps.names[i] != 'chassis_dummy':
            z, = struct.unpack_from('<f', record, 44)
            struct.pack_into('<f', record, 44, z + dz)
    # Preserve the disc mesh, including its centre relative to the blades.
    # SA animates misc_a using the donor pivot. Its lowest horizontal blade
    # must meet the moving collision triangles at the same height.
    def vertices(rig, index):
        geo, = [g for f, g, _ in rig.parts if f == index]
        mesh = bytearray(rig.geometry[geo])
        flags, triangles, count, morphs = struct.unpack_from('<4I', mesh, 24)
        if morphs != 1 or flags & 0x1000000 or not count:
            raise ValueError('Invalid fork geometry')
        start = 40 + count * (4 * bool(flags & 8) + 8 * ((flags >> 16) & 255)) + triangles * 8
        xyz = [struct.unpack_from('<3f', mesh, start + 24 + i * 12) for i in range(count)]
        return geo, mesh, start, xyz
    geo, mesh, start, points = vertices(ps, fork)
    _, _, _, donor = vertices(sa, frame)
    def base(points):
        x, y, z = zip(*points)
        return (min(x) + max(x)) / 2, (min(y) + max(y)) / 2, min(z)
    offset = [a - b for a, b in zip(base(donor), base(points))]
    for pos in [start, *range(start + 24, start + 24 + len(points) * 12, 12)]:
        xyz = struct.unpack_from('<3f', mesh, pos)
        struct.pack_into('<3f', mesh, pos, *(v + d for v, d in zip(xyz, offset)))
    ps.geometry[geo] = bytes(mesh)
    ps.extensions[fork] = sa.extensions[frame]
    ps.records[fork] = bytearray(sa.records[frame])
    struct.pack_into('<i', ps.records[fork], 48, ps.names.index('chassis_dummy'))
    ps.names[fork] = 'misc_a'


CAR_DUMMIES = {'headlights': 0x60, 'taillights': 0x70, 'ped_frontseat': 0xA0,
               'ped_backseat': 0xB0, 'exhaust': 0xC0}


def restore_car_dummies(rig, game, model):
    """Recover stripped attachment frames from SLUS-21590 CVehicleModelInfo."""
    import math
    base = game.model(model)
    if not base or game.data[base + 16] != 6 or struct.unpack_from('<I', game.data, base + 84)[0]:
        raise ValueError(f'Invalid vehicle model {model}')
    # The PS2 dummy table stores padded vectors. These are chassis-local
    # coordinates in the identity chassis checked by wheel_rig.
    for name, offset in CAR_DUMMIES.items():
        if name in rig.names:
            continue
        position = struct.unpack_from('<3f', game.data, base + offset)
        if not any(position):
            continue
        if not all(math.isfinite(v) and abs(v) < 100 for v in position):
            raise ValueError(f'Invalid {name} in vehicle {model}')
        frame = struct.pack('<12fii', 1,0,0, 0,1,0, 0,0,1, *position, 0, 0)
        rig.records.append(bytearray(frame))
        rig.extensions.append(rw_chunk(3, rw_chunk(0x253F2FE, name.encode('ascii'))))
        rig.names.append(name)


def wheel_rig(source,donor,mesh,game,model):
    ps,sa=Rig(source),Rig(donor)
    wheels={f'wheel_{side}{end}_dummy' for side in 'lr' for end in 'fb'}
    if not wheels.issubset(ps.names) or not wheels.issubset(sa.names) or 'wheel' in ps.names:
        return None
    # Some exporters leave the wheel child unnamed. Its parent is the
    # authoritative binding used by CVehicleModelInfo.
    wheel=[p for p in sa.parts if struct.unpack_from('<i',sa.records[p[0]],48)[0]==sa.names.index('wheel_rf_dummy')]
    if len(wheel)!=1 or 'chassis_hi' not in ps.names or 'chassis_dummy' not in ps.names:return None
    chassis=ps.names.index('chassis_dummy')
    # These two hierarchies are interchangeable only for identity chassis.
    matrix=struct.unpack_from('<12f',ps.records[chassis])
    if max(abs(a-b) for a,b in zip(matrix,(1,0,0,0,1,0,0,0,1,0,0,0)))>.001:return None
    for i,name in enumerate(ps.names):
        parent=struct.unpack_from('<i',ps.records[i],48)[0]
        if name.startswith('wheel_') and name.endswith('_dummy') and parent==chassis:
            struct.pack_into('<i',ps.records[i],48,0)
        if name.startswith('extra') and parent==0 and chassis<i:
            struct.pack_into('<i',ps.records[i],48,chassis)
    f,g,atom=wheel[0]
    frame=sa.records[f]
    struct.pack_into('<i',frame,48,ps.names.index('wheel_rf_dummy'))
    mapped=bytearray(atom)
    struct.pack_into('<II',mapped,24,len(ps.records),len(ps.geometry))
    ps.parts.append((len(ps.records),len(ps.geometry),bytes(mapped)))
    ps.geometry.append(mesh)
    ps.extensions.append(sa.extensions[f])
    ps.records.append(frame)
    ps.extension=sa.extension
    restore_car_dummies(ps, game, model)
    bind_forks(ps, sa)
    return ps.serialize()

def articulated_rig(source,donor):
    """Keep SA seat/engine anchors and bind matching PS2 articulated meshes."""
    if any(k not in (1,14,26,20,3) for b in (source,donor) for k,i,j in chunks(b,12,len(b))):
        return None
    ps,sa=Rig(source),Rig(donor)
    def index(rig):
        out={}
        for frame,geo,atom in rig.parts:
            name=rig.names[frame]
            if not name or name in out:return {}
            parent=struct.unpack_from('<i',rig.records[frame],48)[0]
            out[name]=(geo,rig.names[parent] if parent>0 else '',struct.unpack_from('<12f',rig.records[frame]))
        return out
    meshes,slots=index(ps),index(sa)
    if not meshes or not slots or meshes.keys()-slots.keys():return None
    if any(not k.startswith(('static_prop','moving_prop')) for k in slots.keys()-meshes.keys()):return None
    for name,(geometry,parent,matrix) in meshes.items():
        slot,attach,pose=slots[name]
        if parent!=attach or max(abs(a-b) for a,b in zip(matrix,pose))>.001:return None
        sa.geometry[slot]=ps.geometry[geometry]
    return sa.serialize()

