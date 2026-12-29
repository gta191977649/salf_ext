"""Offline checks of the compiled VCS world, including the actual staged IPL arrays."""
import json, math, unittest
from pathlib import Path
from collections import Counter

ROOT=Path(__file__).resolve().parents[1]/'build'
CITY=ROOT/'city'
GUEST=ROOT/'sandbox/update/gtavcs/data/maps'

class World(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.rows=json.loads((CITY/'placements.json').read_text())
        cls.meta=json.loads((GUEST/'index.json').read_text())

    def test_native_links(self):
        tables=[(GUEST/name).read_text().splitlines()[1:-1] for name in self.meta['ipl']]
        self.assertEqual(sum(map(len,tables)),len(self.rows))
        self.assertLessEqual(max(map(len,tables)),3500)
        for r in self.rows:
            row=tables[r['ipl']][r['index']].split(',')
            self.assertEqual((int(row[0]),int(row[2]),int(row[10])),(r['slot'],r['area'],r['lod']))
            if r['lod']<0:continue
            parent=self.rows[r['parent']]
            self.assertEqual((parent['ipl'],parent['index'],parent['dim']), (r['ipl'],r['lod'],r['dim']))
            if parent['hours'] != r['hours']:
                self.assertTrue(parent['hours'] and r['hours'])
                self.assertEqual(parent['related'],r['model'])
                self.assertEqual(parent['position'],r['position'])
            self.assertEqual(parent['parent'],-1)
            self.assertTrue(parent['related']==r['model'] or r['related']==parent['model'])
        self.assertGreater(self.meta['links'],1000)

    def test_original_coordinates(self):
        tables=[(GUEST/name).read_text().splitlines()[1:-1] for name in self.meta['ipl']]
        source=json.loads((CITY/'world.json').read_text())['placements']
        self.assertEqual(len(source),len(self.rows))
        for original,p in zip(source,self.rows):
            xyz=tables[p['ipl']][p['index']].split(',')[3:6]
            for raw,actual in zip(original['position'],xyz):
                self.assertAlmostEqual(raw,float(actual),places=5)
        self.assertTrue(any(p['position'][2]<-100 for p in source))
        self.assertTrue(any(float(line.split()[11])<-100 for line in (GUEST/'enex.tsv').read_text().splitlines()))

    def test_profiles(self):
        profiles={s.split()[0]:s.split()[1:] for s in (GUEST.parent/'object.dat').read_text().splitlines() if s!='*'}
        for r in self.rows:
            dynamic=r['kind'] in ('object','breakable_object')
            self.assertEqual(r['name'] in profiles,dynamic)
            if dynamic:
                data=profiles[r['name']]
                self.assertGreater(float(data[0]),0)
                self.assertEqual(bool(int(data[7]) or int(data[10])),r['kind']=='breakable_object')
                if int(data[7])==200:self.assertTrue(r['fragments'])
        counts=Counter(r['kind']for r in self.rows)
        self.assertEqual(counts,self.meta['classes'])
        self.assertLess(counts['object']+counts['breakable_object'],2500)

    def test_room_coordinates(self):
        swaps=json.loads((CITY/'world.json').read_text())['swaps']
        expected={(int(h),int(state)):(self.meta['areas'][str(dim)],x,y,z,radius)
                  for h,state,dim,model,x,y,z,radius in swaps}
        lines=[line.split() for line in (GUEST/'rooms.tsv').read_text().splitlines()]
        self.assertEqual(len(lines),len(expected))
        for h,state,area,*coords in lines:
            self.assertEqual((int(area),*map(float,coords)),expected[int(h),int(state)])
        self.assertEqual(len(set(self.meta['ipl'])),len(self.meta['ipl']))

    def test_shared_returns(self):
        rows=[line.split() for line in (GUEST/'enex.tsv').read_text().splitlines()]
        # Different outside doors that use one shop template need a matching
        # return trigger, and no automatic bounce-back at the landing point.
        for a,b in zip(rows[::2],rows[1::2]):
            for origin,target in ((a,b),(b,a)):
                x,y,z=map(float,origin[9:12])
                tx,ty,tz,w,d,angle=map(float,target[2:8])
                c,s=math.cos(math.radians(angle)),math.sin(math.radians(angle))
                self.assertTrue(abs((x-tx)*c+(y-ty)*s)>w/2 or abs((y-ty)*c-(x-tx)*s)>d/2 or abs(z-tz)>1.8,origin[0])
        # Shared interiors are identified by the native model marker. Each
        # source store must return to its own exterior even on a shared route.
        outside = {}
        for row in rows:
            if row[0].startswith('SHOPMON_') and row[1] != '0':
                outside.setdefault(tuple(row[1:5]), []).append(tuple(row[9:12]))
        self.assertTrue(any(len(doors) > 1 for doors in outside.values()))
        for doors in outside.values():
            self.assertEqual(len(set(doors)), len(doors))

    def test_portals(self):
        allowed={r['area']for r in self.rows}
        self.assertNotIn(13,allowed)
        self.assertLess(max(allowed),128)
        rows=[line.split() for line in (GUEST/'enex.tsv').read_text().splitlines()]
        self.assertEqual(len(rows),self.meta['portals']*2)
        for a,b in zip(rows[::2],rows[1::2]):
            self.assertEqual((a[0],a[1],a[8]),(b[0],b[8],b[1]))
            self.assertTrue({int(a[1]),int(b[1])}<=allowed)
            self.assertTrue(all(math.isfinite(float(s)) for s in a[1:]+b[1:]))
        self.assertIn('ARMYH',[p[0]for p in rows])
        self.assertEqual(len({p[0] for p in rows if p[0].startswith('SHOPMON_')}),30)
        self.assertEqual(len((GUEST/'rooms.tsv').read_text().splitlines()),self.meta['swaps'])
