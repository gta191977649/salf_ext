"""Checks on JERA1 facial skinning and the 60 Hz playback buffer."""
import json
import struct
import unittest
from pathlib import Path
import numpy as np
from tools.Assets.facial import interpolate, NAMES, FRAMES, SCALE

SCENE=Path(__file__).resolve().parents[1]/'build/cinematics/jera1'
class FacialTests(unittest.TestCase):
    def test_shortest_arc_and_parent_translation(self):
        # Same 90 degree orientation stored as opposite quaternions.
        k=np.array([[0,0,1,1,0,0,0,0],[0,0,-1,-1,1,2,0,0]],float)
        m=interpolate(k,np.eye(4),62)
        self.assertTrue(np.allclose(m[30]@[1,0,0,1],[1,1,0,1]))
        self.assertTrue(np.allclose(m[60],m[61]))
        bind=np.eye(4)
        bind[1,3]=.1
        self.assertTrue(np.allclose(interpolate(k[:,:5],bind,2)[:,1,3],.1))
    def test_original_skin_reference(self):
        data=json.loads((SCENE/'scene.json').read_text())
        for actor in NAMES:
            face=data['actors']['faces'][actor]
            self.assertEqual((face['joints'],face['vertices'],face['frames']),(22,306,8413))
            self.assertEqual(face['validation']['samples'],4896)
            self.assertLess(face['validation']['max_error_mm'],.005)
    def test_face_stream(self):
        for name in NAMES:
            path=SCENE/'faces'/f'{name}.bin'
            with path.open('rb') as f:
                magic,v,n,frames,rate,scale=struct.unpack('<4s5I',f.read(24))
                self.assertEqual((magic,n,frames,rate,scale),(b'FAC1',306,FRAMES,60,SCALE))
                ids=np.frombuffer(f.read(n*2),'<u2')
                self.assertTrue((ids[1:]>ids[:-1]).all() and ids[-1]<v)
                base=np.frombuffer(f.read(n*12),'<f4')
                self.assertTrue(np.isfinite(base).all())
                off=f.tell()
            self.assertEqual(path.stat().st_size,off+frames*n*12)
            keys=np.memmap(path,dtype='<i2',mode='r',offset=off,shape=(frames,n,6))
            # Measure motion over the line. Its endpoints can have nearly the same mouth shape.
            start=2340 if name=='csjerry' else 7800
            self.assertGreater(np.ptp(keys[start:start+90,:,:3].astype(float),axis=0).max()/scale,.003)
            self.assertLess(np.abs(keys[::4,:,:3]).max()/scale,.04)
            length=np.linalg.norm(keys[::30,:,3:].astype(float)/32767,axis=-1)
            self.assertTrue(np.allclose(length,1,atol=.0001))
