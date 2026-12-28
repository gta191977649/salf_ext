"""Verify VC-style cutscene archive names, sectors and VCS key data."""
from pathlib import Path
import struct
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tools.Assets.disc import Disc, ISO, u32


def archive(index, bank):
    result = {}
    for sector, size, key in struct.iter_unpack('<II24s', index):
        name = key.partition(b'\0')[0].decode('ascii')
        if not size or name in result or (sector+size)*2048 > len(bank):
            raise ValueError(name)
        result[name] = memoryview(bank)[sector*2048:(sector+size)*2048]
    return result


def chunks(data):
    pos = 0
    while pos < len(data):
        kind, n = struct.unpack_from('<4sI', data, pos)
        if pos+8+n > len(data):
            raise ValueError('truncated IFP')
        yield kind, data[pos+8:pos+8+n]
        pos += 8 + (n+3)//4*4
    if pos != len(data):
        raise ValueError('IFP alignment')


class PcCutscenes(unittest.TestCase):
    def test_disc_to_archive(self):
        disc = Disc(ISO)
        anim = ROOT / 'build/sandbox/update/gtavcs/anim'
        source = archive(*[disc.read(*disc.locate('PS2/MOCAPPS2.'+ext)) for ext in ('DIR','IMG')])
        pc = archive((anim/'cuts.dir').read_bytes(), (anim/'cuts.img').read_bytes())
        scenes = {k.partition('.')[0] for k in source}
        self.assertEqual(len(scenes),49)
        self.assertEqual(set(pc),{s+'.'+ext for s in scenes for ext in ('CUT','DAT','IFP')})
        animations = tracks = 0
        for scene in sorted(scenes):
            raw = source[scene+'.CUT']
            self.assertEqual(bytes(pc[scene+'.CUT']).rstrip(b'\0'), bytes(raw[32:u32(raw,8)]).partition(b'\0')[0])
            cam = source[scene+'.CAM']
            series = bytes(pc[scene+'.DAT']).split(b';')
            self.assertEqual(len(series),6)
            for address, part, width in zip(struct.unpack_from('<4I',cam,32),series,(4,4,10,10)):
                values = list(map(float,part.replace(b'f',b'').replace(b',',b' ').split()))
                self.assertEqual(len(values),1+width*int(values[0]))
                packed = struct.pack('<%df'%len(values),*values)
                for x,y in zip(struct.iter_unpack('<f',packed),struct.iter_unpack('<f',cam[address:address+len(packed)])):
                    if x != y:
                        self.assertAlmostEqual(x[0],y[0],places=8)
            motion = source[scene+'.ANIM']
            ifp = pc[scene+'.IFP']
            self.assertEqual(ifp[:4],b'ANPK')
            blocks = list(chunks(ifp[8:8+u32(ifp,4)]))
            count = u32(blocks[0][1],0)
            self.assertEqual(len(blocks), 1+2*count)
            for i in range(count):
                animations += 1
                header = u32(motion,32+4*i)
                name = bytes(motion[header+4:header+28]).partition(b'\0')[0]
                self.assertEqual(blocks[1+2*i],(b'NAME',name+b'\0'))
                kind, group = blocks[2+2*i]
                self.assertEqual(kind,b'DGAN')
                channels = list(chunks(group))
                slots = u32(motion,header+28)&65535
                base = u32(motion,header)
                rows = [struct.unpack_from('<HHIHH',motion,base+12*j) for j in range(slots)]
                live = [r for r in rows if r[1]]
                self.assertEqual(len(live),u32(channels[0][1],0))
                self.assertEqual(len(live),len(channels)-1)
                for (flag,n,address,tag,_),(_,channel) in zip(live,channels[1:]):
                    tracks += 1
                    (_,desc),(fmt,data) = list(chunks(channel))
                    self.assertEqual((u32(desc,28),u32(desc,40)),(n,tag))
                    moving = bool(flag&2)
                    self.assertEqual(fmt,b'KRT0' if moving else b'KR00')
                    width = 8 if moving else 5
                    self.assertEqual(len(data),width*4*n)
                    for key in {0,n-1}:
                        ps2 = struct.unpack_from('<%de'%width,motion,address+key*width*2)
                        out = struct.unpack_from('<%df'%width,data,key*width*4)
                        self.assertEqual(out[:-1],(-ps2[0],-ps2[1],-ps2[2],ps2[3],*ps2[5:]))
        self.assertEqual((animations,tracks),(214,6679))

