"""Offline checks on this machine's compiled lab, without starting GTA."""
from pathlib import Path
import json
import struct
import subprocess
import unittest

BUILD=Path(__file__).resolve().parents[1]/'build'
LAB=BUILD/'sandbox'

class Runtime(unittest.TestCase):
    def cli(self,mode,code=0):
        p=subprocess.run([BUILD/'scm.exe',mode,BUILD/'disc','120'],capture_output=True,encoding='utf8',timeout=25)
        self.assertEqual(p.returncode,code,p.stderr)
        return p.stdout+p.stderr
    def test_scan_all(self):
        self.assertIn('252205 instructions scanned; 101 mission segments',self.cli('scan'))
    def test_unknown_engine_stops_strict(self):
        result=self.cli('strict',1)
        self.assertIn('BLOCKED MAIN ip=7814 severity=FATAL unsupported engine command',result)
        self.assertNotIn('op=0289 7',result)
    def test_original_entrypoints(self):
        result=self.cli('audit')
        self.assertIn('mode=exploration only',result)
        self.assertIn('ip=0x3fb03 op=0028 0 -1709.47 -306.718 14.8654 $677=',result)
        self.assertIn('MAIN m=-1 ip=0x7a96 op=0289 7',result)
        self.assertIn('ip=0x3fc30 op=033a "JER_A1"',result)
        self.assertIn('player_requests=1 soldier_requests=1',result)
        self.assertIn('op=0160 @52=218',result)
    def test_office_data(self):
        data = (LAB/'update/gtavcs/.install/retarget/jera1/actors.bin').read_bytes()
        reference = (BUILD/'actors.bin').read_bytes()
        # The original CUT orders actors by appearance, the older reference by slot.
        def records(blob):
            size = 24 + 8413 * 24
            return sorted(blob[i:i + size] for i in range(12, len(blob), size))
        self.assertEqual(data[:12], reference[:12])
        self.assertEqual(records(data), records(reference))
        self.assertEqual(struct.unpack_from('<4sII',data),(b'ACT2',8413,7))
        ids=set()
        stride=24+8413*24
        self.assertEqual(len(data),12+7*stride)
        for i in range(7):
            mid,name,end=struct.unpack_from('<I16sI',data,12+i*stride)
            self.assertTrue(0<end<=8412)
            if mid<100:
                self.assertEqual(end,8306 if name.rstrip(b'\0')==b'cs_swivchair' else 8412)
            self.assertTrue(name.startswith(b'cs'))
            ids.add(mid)
        self.assertEqual(ids,{17,18,19,19081,19082,19083,19084})
    def test_stream_and_bounds(self):
        img=(LAB/'update/gtavcs/models/baxter.img').read_bytes()
        self.assertEqual(img[:4],b'VER2')
        assets={}
        for i in range(struct.unpack_from('<I',img,4)[0]):
            start,n,_,raw=struct.unpack_from('<IHH24s',img,8+i*32)
            key=raw.rstrip(b'\0')
            self.assertNotIn(key,assets)
            self.assertLessEqual((start+n)*2048,len(img))
            assets[key]=img[start*2048:(start+n)*2048]
        table=(LAB/'update/gtavcs/data/vcposes.tsv').read_text().splitlines()
        motions = {(int(g), int(i)): name for g, i, flags, name, *_ in (row.split() for row in table)}
        self.assertEqual(len(motions), len(table))
        self.assertEqual(len(motions), 902)
        self.assertEqual(motions[0, 15], 'idle_taxi')
        self.assertEqual(motions[65, 332], 'umb_4_box_carry_f')
        self.assertEqual(motions[66, 338], 'lou_a3_listen')
        self.assertEqual(motions[107, 460], 'lou_b1_point')
        self.assertEqual(motions[108, 462], 'lou_b2_sit_lk_up')
        self.assertEqual(motions[0, 40], 'floor_hit')
        self.assertEqual(motions[0, 153], 'duck_down')
        self.assertEqual(motions[7, 214], 'punchr')
        self.assertEqual(motions[7, 215], 'kick_floor')
        self.assertEqual(motions[7, 216], 'fightppunch')
        self.assertEqual(motions[10, 218], 'weapon_golfclub')
        self.assertEqual(motions[0, 157], 'handscower')
        self.assertEqual(motions[28, 229], 'strip_b')
        self.assertEqual(motions[28, 230], 'strip_c')
        self.assertEqual(motions[93, 420], 'phi_a1_yeeha')
        self.assertEqual(motions[80, 389], 'carry_case')
        self.assertEqual(motions[80, 390], 'carry_case')
        self.assertEqual(motions[0, 132], 'getup')
        self.assertEqual(motions[81, 391], 'dia_c4_sat_idle')
        self.assertEqual(motions[84, 397], 'gon_c3_snort')
        self.assertEqual(motions[25, 219], 'bather')
        self.assertEqual(len(motions),len(table))
        self.assertEqual(motions[88, 409], 'jer_a2_idle')
        self.assertEqual(motions[120, 517], 'hbb_left')
        for block,count in [(b'vcposes',len(motions)),(b'vcoffice',3)]:
            self.assertEqual(struct.unpack_from('<4sI24sI',assets[block+b'.ifp'])[2:],(block.ljust(24,b'\0'),count))
        col=assets[b'bxbase.col']
        def shapes(blob):
            by_name={}
            at=0
            while at+120<=len(blob) and blob[at:at+4]==b'COL3':
                size,key=struct.unpack_from('<I22s',blob,at+4)
                by_name[key.split(b'\0')[0]]=blob[at:at+8+size]
                at+=8+size
            return by_name
        old=shapes((BUILD/'player/baxter.col').read_bytes())
        staged=shapes(col)
        for name,data in old.items():
            if name==b'bx6466':
                self.assertEqual(staged[name][8:72],data[8:72])
                self.assertEqual(staged[name][72:],bytes(48))
            else:
                expected=bytearray(data)
                for n,field,stride in zip(struct.unpack_from('<3H',data,72),(84,88,100),(20,28,8)):
                    start=4+struct.unpack_from('<I',data,field)[0]
                    for i in range(n):
                        light=start+(i+1)*stride-1
                        if not expected[light]:expected[light]=0x6f
                self.assertEqual(staged[name],expected,name)
        for model,clip in [(17,'csplr'),(18,'csjerry')]:
            face=(BUILD/'cinematics/jera1/faces'/(clip+'.dff')).read_bytes()
            self.assertTrue(assets[f'office{model}.dff'.encode()].startswith(face))
        for i in range(19081,19085):
            self.assertIn(f'office{i}'.encode()+b'\0',col)
        directory = (LAB/'update/gtavcs/models/gta3.dir').read_bytes()
        models = {row[2].rstrip(b'\0') for row in struct.iter_unpack('<II24s', directory)}
        for model in (0, 11, 15, 135, 143, 151):
            for extension in ('dff', 'txd'):
                self.assertIn(f'vcs{model}.{extension}'.encode(), models)
        for name in [f'office{i}' for i in (17,18,19,19081,19082,19083,19084)]:
            for ext in ('.dff','.txd'):
                self.assertIn((name+ext).encode(),assets)
    def test_isolation(self):
        self.assertFalse((LAB/'gta_sa.exe').exists())
        self.assertTrue((LAB/'userfiles').is_dir())
        source=Path('D:/Game/gtasa_clean')
        for rel in ('data/gta.dat','data/default.dat','data/script/main.scm','data/peds.ide','scripts/SALF.asi','anim/ped.ifp','data/object.dat'):
            self.assertEqual((source/rel).read_bytes(),(LAB/rel).read_bytes(),rel)
        pack=LAB/'userfiles/MPACK/MPACK4'
        self.assertEqual((pack/'MPACK.DAT').read_bytes(),b'4#Vice City Stories#')
        self.assertIn(b'Vice City Stories\0',(pack/'TEXT.GXT').read_bytes())
        scm=(pack/'SCR.SCM').read_bytes()
        self.assertTrue(scm.endswith(b'VCS4\x4e\x00'))
        self.assertLess(len(scm),2048)
        self.assertIn(b'VCSBOOT',scm)
        guest=LAB/'update/gtavcs'
        data=(guest/'data/gta_vcs.dat').read_text()
        self.assertEqual([row for row in data.splitlines() if row.startswith('IPL ')],
                         [r'IPL UPDATE\GTAVCS\DATA\BAXTER.ZON',*['IPL UPDATE\\GTAVCS\\DATA\\MAPS\\'+s.upper() for s in json.loads((guest/'data/maps/index.json').read_text())['ipl']]])
        self.assertNotIn('SCRIPT.IMG',data)
        self.assertEqual((guest/'data/maps/baxter.ipl').read_bytes(),(BUILD/'player/baxter.ipl').read_bytes())
        for model in (0, 11, 15, 135, 143, 151):
            label = f', vcs{model},'.encode()
            self.assertNotIn(label, (LAB/'data/peds.ide').read_bytes())
            self.assertIn(label, (guest/'data/peds.ide').read_bytes())
    def test_no_sa_streamed_world(self):
        excluded=0
        for name in ('gta3','gta_int'):
            idx=(LAB/'update/gtavcs/.install/host'/f'{name}.dir').read_bytes()
            self.assertEqual(idx[:4],b'VER2')
            self.assertEqual(len(idx),8+32*struct.unpack_from('<I',idx,4)[0])
            with (LAB/'models'/f'{name}.img').open('rb') as stream:
                origin=stream.read(len(idx))
            for pos in range(8,len(idx),32):
                key=idx[pos+8:pos+32].split(b'\0')[0].lower()
                if key==b'excluded.vcs':
                    excluded+=1
                    continue
                self.assertFalse(key.endswith((b'.ipl',b'.dat',b'.scm')))
                self.assertEqual(idx[pos:pos+32],origin[pos:pos+32])
        self.assertGreater(excluded,12000)

    def test_guest_media(self):
        root=LAB/'update/gtavcs'
        guest=root/'data'
        stations=[s.split() for s in (root/'audio/radio.tsv').read_text().splitlines()]
        self.assertEqual([int(r[0]) for r in stations],list(range(9)))
        self.assertEqual(stations[8][1],'EMOTION')
        for _,name,size in stations:
            self.assertEqual(int(size)%16384,0)
            self.assertEqual((root/'audio/streams'/(name+'.vb')).stat().st_size,int(size))
        self.assertFalse((root/'data/script/input.txt').exists())
        self.assertEqual((root/'data/main.scm').read_bytes(),(BUILD/'disc/main.scm').read_bytes())
        count=0
        for file in [root/'.install/host/gta3.dir',root/'.install/host/gta_int.dir',root/'models/baxter.img',root/'models/city.img',root/'models/radar.img']:
            with file.open('rb') as stream:
                header=stream.read(8)
                entries=[stream.read(32)[8:].split(b'\0')[0].lower() for _ in range(struct.unpack_from('<I',header,4)[0])]
                count+=sum(x.endswith(b'.col') for x in entries)
                if file.name=='radar.img':
                    self.assertTrue(all(f'radar{i:02d}.txd'.encode() in entries for i in range(144)))
        self.assertLess(count,255)
        city=json.loads((BUILD/'city/city.json').read_text())['counts']
        self.assertGreater(city['MAINLA'],1500)
        self.assertGreater(city['BEACH'],3500)
        self.assertEqual(city['placements'],sum(len((root/'data/maps'/p).read_text().splitlines())-2 for p in json.loads((root/'data/maps/index.json').read_text())['ipl']))
        self.assertEqual(city['water'],len((guest/'water.dat').read_text().splitlines())-1)

    def test_roster_streams(self):
        import re, collections
        root=LAB/'update/gtavcs'
        guest=root/'data'
        names=set()
        for bank in ['gta3.img','baxter.img']:
            with (root/'models'/bank).open('rb') as stream:
                tag,n=struct.unpack('<4sI',stream.read(8))
                self.assertEqual(tag,b'VER2')
                for i in range(n):
                    at,length,_,name=struct.unpack('<IHH24s',stream.read(32))
                    self.assertGreater(length,0)
                    self.assertLessEqual((at+length)*2048,(root/'models'/bank).stat().st_size)
                    names.add(name.split(b'\0')[0].decode('ascii').lower())
        slots={}
        for filename in ['peds.ide','vehicles.ide','default.ide']:
            for line in (guest/filename).read_text('latin1').splitlines():
                if re.match(r'^\d+,',line):
                    mid,model,txd,*_=re.split(r'[,\s]+',line)
                    slots[int(mid)]=(model.lower()+'.dff',txd.lower()+'.txd')
        ids,used=set(),set()
        counts=collections.Counter()
        for line in (guest/'models.tsv').read_text().splitlines():
            i,sa,k=line.split()
            self.assertNotIn(int(i),ids)
            self.assertNotIn(int(sa),used)
            ids.add(int(i));used.add(int(sa));counts[k]+=1
            dff,txd=slots[int(sa)]
            self.assertIn(dff,names)
            self.assertIn(txd,names)
        self.assertEqual(counts,{'vehicle':111,'weapon':38,'ped':161})
        self.assertEqual((root/'anim/ped.ifp').read_bytes(),(BUILD/'roster/ped.ifp').read_bytes())
        self.assertEqual((root/'anim/ped.ifp').read_bytes()[:4],b'ANP3')
        clips=json.loads((BUILD/'roster/roster.json').read_text())['clips']
        self.assertIn('walk_player',clips)
        self.assertIn('run_player',clips)
        self.assertIn('idle_stance',clips)
        labels=(root/'text/radio-names.txt').read_text().splitlines()
        self.assertEqual(labels,['Flash FM','V Rock','Paradise','VCPR','VCFL Radio','The Wave 103',
                                 'Fresh 105 FM','Espantoso','Emotion 98.3','Radio Off'])
