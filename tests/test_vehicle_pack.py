"""Check the precise clumps SA will stream, not just the build manifest."""
import hashlib
import json
from pathlib import Path
import struct
import sys
import unittest
import wave

ROOT=Path(__file__).resolve().parents[1]
BUILD=ROOT/'build'
PACK=BUILD/'sandbox/update/gtavcs'
sys.path.insert(0, str(ROOT))
from tools.Assets import roster
from tools.Assets.vehicle_rw import Rig,children
from vcs_model_assets import chunks,vehicle_material_textures,native_textures

class InstalledVehicles(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.models={m['id']:m for m in json.loads((BUILD/'roster/roster.json').read_text())['models']
                    if m['kind']=='vehicle' and 'sa' in m}
        cls.rows={int(r[0]):r for row in (PACK/'data/vehicles.ide').read_text('latin1').splitlines()
                  if (r:=row.split(','))[0].isdigit()}
        cls.img=(PACK/'models/gta3.img').read_bytes()
        cls.assets={}
        for i in range(struct.unpack_from('<I',cls.img,4)[0]):
            start,n,_,name=struct.unpack_from('<IHH24s',cls.img,8+i*32)
            member=name.split(b'\0')[0].decode().lower()
            if member in cls.assets or (start+n)*2048>len(cls.img):
                raise ValueError('invalid directory '+member)
            cls.assets[member]=(start*2048,n*2048)

    def test_level_boxes_match_ps2_map(self):
        data = roster.GameData(roster.load_disc(roster.DEFAULT_ISO, False)).data
        zones, = struct.unpack_from('<I', data, 0x48)
        table, = struct.unpack_from('<I', data, zones + 0x20)
        count, = struct.unpack_from('<H', data, zones + 0x6c)
        rows = (PACK / 'data/map.zon').read_text().splitlines()
        self.assertEqual(len(rows), count)
        for index, row in enumerate(rows):
            name, kind, *bounds, level = row.split()
            raw = data[table + 56 * index:table + 56 * index + 40]
            self.assertEqual(raw[:8].split(b'\0')[0], name.encode('ascii'))
            self.assertEqual(raw[8:], struct.pack('<6fII', *map(float, bounds), int(kind), int(level)))

    def file(self,name,kind):
        pos,size=self.assets[name]
        actual,n=struct.unpack_from('<II',self.img,pos)
        self.assertEqual(actual,kind,name)
        self.assertLessEqual(n+12,size,name)
        return self.img[pos:pos+12+n]

    def test_external_directory(self):
        directory=(PACK/'models/gta3.dir').read_bytes()
        self.assertEqual(len(directory),len(self.assets)*32)
        for sector,length,key in struct.iter_unpack('<II24s',directory):
            name=key.split(b'\0')[0].decode().lower()
            self.assertEqual(self.assets[name],(sector*2048,length*2048))

    def test_weapon_hud_lookups(self):
        count = 0
        for line in (PACK/'data/default.ide').read_text('latin1').splitlines():
            row = [v.strip().lower() for v in line.split(',')]
            if len(row)<3 or not row[0].isdigit() or not row[2].startswith('vcs'):
                continue
            textures = native_textures(self.file(row[2]+'.txd',22))
            if not textures:
                continue
            original = next(iter(textures.values()))
            lookup = row[1]+'icon'
            alias = textures[lookup]
            self.assertEqual(alias[:32]+alias[64:], original[:32]+original[64:],lookup)
            self.assertEqual(struct.unpack_from('<HH',alias,104),(64,64))
            self.assertTrue(any(alias[119::4]),lookup)
            count += 1
        self.assertEqual(count,37)

    def test_bindings(self):
        self.assertGreaterEqual(len(self.models),109)
        for i,m in self.models.items():
            with self.subTest(vehicle=i):
                row=self.rows[m['sa']]
                self.assertEqual(row[2],m['stream'])
                dff=self.file(row[1]+'.dff',16)
                txd=self.file(row[2]+'.txd',22)
                ext=list(chunks(dff,12,len(dff)))[-1]
                self.assertEqual(ext[0],3)
                self.assertTrue(any(k==0x253f2fa and dff[p:p+3]==b'COL' for k,p,e in children(dff,ext)))
                missing=vehicle_material_textures(dff)-native_textures(txd).keys()
                self.assertFalse(missing-{'vehiclelights128','vehiclelightson128','vortex128x64'},missing)
                if m['geometry']!='disc':continue
                source=roster.clump(roster.RAW/f'm{i}.dff')
                self.assertEqual(hashlib.sha256(source).hexdigest(),m['meshSHA256'])
                old,new=Rig(source),Rig(dff)
                original = list(old.geometry)
                if 'forks1' in old.names:
                    # The Leeds blade is re-centred on SA's moving COL pivot.
                    # Check the translation, every vertex and all other data.
                    self.assertNotIn('forks1', new.names)
                    self.assertEqual(new.names.count('misc_a'), 1)
                    before, = [g for f, g, _ in old.parts if old.names[f] == 'forks1']
                    after, = [g for f, g, _ in new.parts if new.names[f] == 'misc_a']
                    src = original.pop(before)
                    dst = new.geometry[after]
                    flags, tris, count, _ = struct.unpack_from('<4I', src, 24)
                    start = 40 + count * (4 * bool(flags & 8) + 8 * ((flags >> 16) & 255)) + tris * 8
                    end = start + 24 + 12 * count
                    self.assertEqual(src[:start], dst[:start])
                    self.assertEqual(src[start+12:start+24], dst[start+12:start+24])
                    self.assertEqual(src[end:], dst[end:])
                    def difference(pos):
                        return tuple(a-b for a,b in zip(struct.unpack_from('<3f',dst,pos),struct.unpack_from('<3f',src,pos)))
                    offset = difference(start)
                    for pos in range(start + 24, end, 12):
                        for a,b in zip(offset, difference(pos)):
                            self.assertAlmostEqual(a, b, places=5)
                    donor = Rig(roster.clump(roster.VEH / (m['name'] + '.dff')))
                    self.assertEqual(new.records[new.names.index('misc_a')][:48],
                                     donor.records[donor.names.index('misc_a')][:48])
                self.assertFalse(set(original)-set(new.geometry),'missing original geometry')
                for n,frame in enumerate(new.records):
                    parent=struct.unpack_from('<i',frame,48)[0]
                    self.assertTrue(-1<=parent<n,(n,parent))
                if row[3] in ('car','bike'):
                    for a,b in zip(row[12:14],m['wheelScale']):
                        self.assertAlmostEqual(float(a),b,places=4)

    def test_road_graph(self):
        game = roster.GameData(roster.load_disc(roster.DEFAULT_ISO, False))
        nodes, links, _, _ = roster.traffic.read_graph(game.data, [0] * 4)
        rows = (PACK / 'data/paths/roads.dat').read_text().splitlines()
        self.assertEqual(len(rows), 3079)
        pedestrian_rows = (PACK / 'data/paths/ped.dat').read_text().splitlines()
        self.assertEqual(len(pedestrian_rows), 5308)
        for node, line in zip(nodes[3079:], pedestrian_rows, strict=True):
            expected = [node['id'], node['x']*8, node['y']*8, node['z'], node['flags']]
            self.assertEqual(list(map(int, line.split())), expected)
        for node, line in zip(nodes, rows):
            pos = node['firstLink']
            edges = links[pos:pos + node['linkCount']]
            expected = [node['id'], node['x']*8, node['y']*8, node['z'], node['flags']]
            expected.extend(link[k] for link in edges for k in ('to', 'weight', 'lanes'))
            self.assertEqual(list(map(int, line.split())), expected)

    def test_empire_models_and_damage_variants(self):
        from tools.Assets.disc import Disc
        from tools.Assets.script_assets import empire_models
        game = roster.GameData(roster.load_disc(roster.DEFAULT_ISO, False))
        source = {struct.unpack_from('<I', game.data, game.model(i) + 8)[0]: i
                  for i in range(game.model_count) if game.model(i)}
        names = list(empire_models(Disc(roster.DEFAULT_ISO).file('SLUS_215.90'), source))
        slots = {int(model): (name, int(slot)) for name, slot, model in
                 (line.split() for line in (PACK / 'data/objects.tsv').read_text().splitlines())}
        rows = (PACK / 'data/maps/empire.dat').read_text().splitlines()
        self.assertEqual(len(rows), 36)
        self.assertEqual(len(set(names)), 36)
        img = (PACK / 'models/baxter.img').read_bytes()
        members = {struct.unpack_from('<24s', img, 16 + 32*i)[0].rstrip(bytes(1)).decode()
                   for i in range(struct.unpack_from('<I', img, 4)[0])}
        for index, (name, model) in enumerate(names):
            group, = struct.unpack_from('<h', game.data, game.model(model) + 32)
            self.assertEqual(list(map(int, rows[index].split())),
                             [index // 6 + 1, index % 3 + 1, index % 6 // 3, model, group])
            self.assertEqual(slots[model][0], name)
            for suffix in ('dff', 'txd'):
                self.assertIn(f'vco{model}.{suffix}', members)

    def test_building_points(self):
        import zlib
        from tools.Assets.disc import Disc
        game = roster.GameData(roster.load_disc(roster.DEFAULT_ISO, False))
        data = game.data
        level = zlib.decompress(Disc(roster.DEFAULT_ISO).file('MAINLA.LVZ'))
        count, table = struct.unpack_from('<2I', level, 0x2d0)
        rows = (PACK / 'data/maps/buildings.dat').read_text().splitlines()
        entities = {idx: m for idx, _, m, _ in game.entities()}
        self.assertEqual(count, 180)
        for i in range(count):
            entity, key, state, _, model = struct.unpack_from('<5I', level, table + 28 * i)
            group, = struct.unpack_from('<h', data, game.model(model) + 32)
            fields = rows[i].split()
            self.assertEqual(list(map(int, fields[:5])), [key, state, entity, model, group])
            matrix = [v for j, v in enumerate(entities[entity]) if j % 4 != 3]
            self.assertEqual(struct.pack('<12f', *map(float, fields[5:])), struct.pack('<12f', *matrix))
        base, = struct.unpack_from('<I', data, 0x94)
        n, = struct.unpack_from('<I', data, base)
        self.assertEqual(n, 63)
        for group in range(n):
            size, pos = struct.unpack_from('<II', data, base + 4 + group * 8)
            for j in range(size):
                p = pos + j * 48
                row = rows[count].split()
                self.assertEqual(list(map(int, row[:4])), [group, *data[p:p+3]])
                self.assertEqual(struct.pack('<4f', *map(float, row[4:])), data[p+16:p+28] + data[p+32:p+36])
                count += 1
        self.assertEqual(len(rows), count)

    def test_shared_wheel_geometry(self):
        game=roster.GameData(roster.load_disc(roster.DEFAULT_ISO,False))
        exported={}
        from tools.Assets.vehicle_rw import resident_wheel,scaled_wheel
        for i,m in self.models.items():
            if m['geometry']!='disc' or m['chassis']!=0:continue
            with self.subTest(vehicle=i):
                model=game.model(i)
                wheel,=struct.unpack_from('<h',game.data,model+0x270)
                self.assertEqual(m['wheelId'],wheel)
                if wheel not in exported:
                    exported[wheel]=resident_wheel(game,wheel,BUILD/'player/vcsconv.exe',BUILD)
                geometry,textures=exported[wheel]
                scale,=struct.unpack_from('<f',game.data,model+88)
                row=self.rows[m['sa']]
                rig=Rig(self.file(row[1]+'.dff',16))
                anchor=rig.names.index('wheel_rf_dummy')
                bound=[rig.geometry[g] for f,g,_ in rig.parts
                       if struct.unpack_from('<i',rig.records[f],48)[0]==anchor]
                self.assertEqual(len(bound),1)
                self.assertEqual(hashlib.sha256(bound[0]).digest(),
                                 hashlib.sha256(scaled_wheel(geometry,scale)).digest())
                txd=native_textures(self.file(row[2]+'.txd',22))
                for name,data in textures.items():
                    self.assertEqual(hashlib.sha256(txd[name]).digest(),hashlib.sha256(data).digest())
        self.assertEqual(len(exported),7)

    def test_vehicle_sources_and_seats(self):
        from tools.Validation.check_vehicles import audit
        rows = {r['vcs']: r for r in audit()}
        self.assertEqual(len(rows), 111)
        self.assertEqual({i for i, r in rows.items() if r['geometry'] != 'pending'}, self.models.keys())
        self.assertEqual(rows[265]['doors'], 2)
        game = roster.GameData(roster.load_disc(roster.DEFAULT_ISO, False))
        self.assertEqual(rows[265]['front_seat'], struct.unpack_from('<3f', game.data, game.model(265) + 0xa0))
        self.assertTrue(all(rows[i]['front_seat'] for i in self.models))

    def test_mission_vehicles(self):
        for source in (218,221,248,252,264,265):
            m=self.models[source]
            self.assertEqual(m['geometry'],'disc',m['name'])
            row=self.rows[m['sa']]
            dff=self.file(row[1]+'.dff',16)
            rig=Rig(dff)
            if source in (218,221):
                anchors={f'wheel_{side}{axis}_dummy' for side in 'lr' for axis in 'fmb'}
                self.assertFalse(anchors-set(rig.names))
                self.assertEqual(sum(struct.unpack_from('<i',rig.records[f],48)[0]==rig.names.index('wheel_rf_dummy')
                                     for f,g,atom in rig.parts),1)
                self.assertIn('xv_vcs_licenseplates_cs',vehicle_material_textures(dff))
            if source==252:
                self.assertTrue({'chassis_hi','wheel_front','wheel_rear','forks_front','forks_rear'}<=set(rig.names))

    def test_installed_speech(self):
        scene=PACK/'audio'
        with wave.open(str(scene/'JERA1.wav')) as f:
            self.assertEqual((f.getnchannels(),f.getframerate(),f.getnframes()),(2,32000,4487168))
        names=set((PACK/'.install/voices.txt').read_text().split())
        self.assertEqual(len(names),32)
        for name in names:
            self.assertEqual((scene/(name+'.wav')).read_bytes(),
                             (BUILD/'cinematics/jera1/exterior'/(name+'.wav')).read_bytes(),name)

if __name__=='__main__':unittest.main()

