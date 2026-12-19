# SPDX-License-Identifier: GPL-3.0-only
"""Synthetic original S1 animation, billboard and palette-effect regressions."""
from array import array
from collections import Counter
import json
from pathlib import Path
import struct
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from export_dynamic import motion_world,part_pose,wheel_slots,reflection_phase
from export_scene import MOTION_VERSION,Scene,placement_frames,rotation
from live_s1 import Bridge
from profile_s1 import LINKS,WAIT_LINK


class MovingScene(Scene):
    """Two placements of a single part with shared animated art and C0."""
    def __init__(self,output):
        self.output=output
        self.track=1
        self.phase=0
        self.counts=Counter()
        self.unsupported=Counter()
        self.vertices=array('f')
        self.normals=array('f')
        self.groups={}
        self.transform_frames={}
        self.instances=[]
        self.models={0:dict(base=0,parts=1,levels=[[16],[0],[0]],animation_frames=2)}
        self.bank=bytearray(0x60+0x30*2)
        struct.pack_into('<I',self.bank,16+0xc,0x60-0x1c)
        for frame in range(2):
            # Non-symmetric column-major reflection. Leave the inverse
            # zero-filled to catch accidental reads of that half of each key.
            struct.pack_into('<12h',self.bank,0x60+0x30*frame,
                             0,16384,0,-16384,0,0,0,0,-16384,10+frame,-2,3)
        self.materials={0:dict(type=0x40,frames=[0,1,0],width=1,height=1),
                        16:dict(type=0xc0,frames=[])}
        self.mlb=bytes([0,1])
        self.palette=[(0,0,0),(12,34,56)]
        self.textures=[]
        self.texture_ids={}
        self.low=[float('inf')]*3
        self.high=[-float('inf')]*3
        self.provenance={}

    def model(self,index):
        return self.models[index]

    def objects(self):
        for i in range(2):
            yield dict(id=str(i),model=0,flags=0,angles=[0,0,0],position=[100*i,0,0],animation=-1)

    def part(self,*unused):
        return dict(name='moving',vertices=[(0,0,0),(1,0,0),(0,1,0)],uv=[(0,0)]*3,
                    polygons=[dict(material=m,indices=[0,1,2],record_normal=(0,0,-1)) for m in (0,16)])


class WorldAnimation(unittest.TestCase):
    def test_placements_keep_independent_world_keys_and_shared_frame_indices(self):
        with tempfile.TemporaryDirectory() as d:
            scene=MovingScene(Path(d)/'world').export()
        self.assertEqual(scene['motion_version'],MOTION_VERSION)
        moving=[b for b in scene['batches'] if 'animation_textures' in b]
        self.assertEqual(len(moving),2)
        for i,b in enumerate(moving):
            self.assertEqual(b['animation_textures'],[0,1,0])
            self.assertEqual(b['animation'],-1)
            self.assertEqual(b['transform_frames'],
                [[0,-1,0,1,0,0,0,0,-1,i*100+10+frame,-2,3] for frame in range(2)])
        self.assertEqual(len(scene['textures']),2)
        self.assertEqual(scene['bounds'],{'min':[9,-2,3],'max':[110,-1,3]})

    def test_c0_uses_untextured_destination_multiply(self):
        with tempfile.TemporaryDirectory() as d:
            exporter=MovingScene(Path(d)/'world')
            result=exporter.export()
        self.assertEqual(result['statistics']['unsupported_triangles_by_type'],{})
        dark=[b for b in result['batches'] if b['source_material_type']==0xc0]
        self.assertEqual(len(dark),2)
        for b in dark:
            self.assertTrue(b['blend'])
            self.assertEqual(b['blend_mode'],'multiply')
            self.assertIsNone(b['texture'])
        self.assertEqual(exporter.vertices[3*9+5:4*9],array('f',[.6,.6,.6,1]))

    def test_truncated_table_or_oversized_count_is_rejected(self):
        s=MovingScene(None)
        for bank,count in ((s.bank[:-1],2),(s.bank,1025),(s.bank,0)):
            with self.assertRaises(ValueError):
                placement_frames(bank,dict(s.model(0),animation_frames=count),0,rotation([0]*3),[0]*3)

    def test_legacy_world_only_regenerated_in_job_folder(self):
        with tempfile.TemporaryDirectory() as d,patch('export_dynamic.Scene') as scene:
            root=Path(d)
            old=root/'scene.json'
            old.write_text('{}')
            job=root/'job'
            self.assertEqual(motion_world(root,2,old,job),job/'World/scene.json')
            scene.assert_called_once_with(root,2,job/'World')
            scene.return_value.export.assert_called_once_with()
            self.assertEqual(old.read_text(),'{}')
            old.write_text(json.dumps(dict(motion_version=MOTION_VERSION)))
            self.assertEqual(motion_world(root,2,old,job),old)
            self.assertEqual(scene.call_count,1)
            legacy=dict(motion_version=MOTION_VERSION,batches=[dict(source_material_type=0xe0)])
            old.write_text(json.dumps(legacy))
            self.assertEqual(motion_world(root,4,old,job),job/'World/scene.json')
            self.assertEqual(json.loads(old.read_bytes()),legacy)
            old.write_text(json.dumps(dict(legacy,smg_version=1)))
            self.assertEqual(motion_world(root,4,old,job),old)
            self.assertEqual(scene.call_count,2)


class ActorAnimation(unittest.TestCase):
    def test_initial_reflection_phase_recovers_without_discarding_scene(self):
        ram=bytearray(0x80)
        for value,expected in ((0xfffffe50,0),(65536,0),(65535,65535),(1234,1234)):
            struct.pack_into('<I',ram,0x40+0x3c,value)
            self.assertEqual(reflection_phase(ram,0x40),expected)

    @patch('live_s1.sky_ranges',return_value=[])
    @patch('live_s1.sky_state',return_value={})
    def test_one_atomic_pose_publishes_low_clock_word_and_live_actor_state(self,*unused):
        b=Bridge(SimpleNamespace(input=Path('/missing'),diagnostic_read_only=True,
                                 parent_pid=None,base_url='http://127.0.0.1:9'))
        b.layout=SimpleNamespace(link=lambda n:n,to_link=lambda n:n,metadata={})
        b.address=LINKS
        b.helper=WAIT_LINK
        b.sp=0x1200
        b.scene_key=('MAP1',100,0x2000,300)
        b.model_bases=[0x3000]
        b.cached_actors=[dict(id='car',model=0,parts=1,list_index=0,
                              guest_address=0x4000,wheel_slots=(0,))]
        ram=bytearray(0x130000)
        ram[WAIT_LINK:WAIT_LINK+11]=b'\x8b\x15'+struct.pack('<I',LINKS['pending'])+b'\x83\xfa\x02\x72\xf5'
        ram[LINKS['world_name']:LINKS['world_name']+4]=b'MAP1'
        for key,value in zip(('rows','models','materials'),b.scene_key[1:]):
            struct.pack_into('<I',ram,LINKS[key],value)
        for at,value in ((b.sp+24,0x1ff4f),(0x8a7c0+0x1c,260),(LINKS['animation_clock'],0x1234abcd),
                         (LINKS['scene_list'],0x4000),(0x2000,0x3000),(0x4020,57344),(0x4048,1472)):
            struct.pack_into('<I',ram,at,value)
        b.api.batch=lambda ranges,helper:({p:bytes(ram[p:p+n]) for p,n in ranges},dict(linear_esp=b.sp))
        b.pose=b.read_pose()
        state=b.state()
        self.assertEqual(state['animation_clock'],0xabcd)
        self.assertEqual(state['instances'][0]['animation'],57344)
        self.assertEqual(state['instances'][0]['angles'],[1472,0,0])
        self.assertTrue(state['instances'][0]['wheel'])
        struct.pack_into('<I',ram,LINKS['scene_list'],0x40004000)
        self.assertEqual(b.read_pose()['instances'],[])

    def test_wheel_identity_uses_part_names_and_available_level(self):
        ram=bytearray(0x900)
        for slot,name in enumerate([b'flx',b'MV_mauto',b'FRX',b'blx',b'fli',b'brx']):
            offset=0x400+slot*0x80
            struct.pack_into('<I',ram,0x18+0x104*(slot%3)+4*slot,offset)
            ram[offset+0x68:offset+0x68+len(name)]=name
        self.assertEqual(wheel_slots(ram,0,6),(0,2,3,5))
        with self.assertRaises(ValueError):wheel_slots(ram[:0x500],0,6)

    def test_live_spin_steering_and_signed_state_come_from_current_sample(self):
        actor=dict(id='actor',guest_address=0,model=0,angles=[0]*3,position=[1,2,3],
                   wheel_slots=(0,),animation=0)
        ram=bytearray(0x60)
        struct.pack_into('<i',ram,0x20,-1)
        struct.pack_into('<6i',ram,0x48,512,128,0,10,20,30)
        pose=part_pose(ram,actor,0)
        self.assertTrue(pose['wheel'])
        self.assertEqual(pose['wheel_root'],dict(position=[1,2,3],rotation=sum(rotation([0]*3),[])))
        self.assertNotIn('wheel_root',part_pose(ram,dict(actor,wheel_slots=()),0))
        self.assertEqual(pose['animation'],-1)
        self.assertEqual(pose['position'],[11,22,33])
        self.assertEqual(pose['rotation'],sum(rotation([512,128,0]),[]))
        struct.pack_into('<i',ram,0x20,57344)
        struct.pack_into('<2i',ram,0x48,640,-128)
        pose=part_pose(ram,actor,0)
        self.assertEqual(pose['animation'],57344)
        self.assertEqual(pose['rotation'],sum(rotation([640,-128,0]),[]))

    def test_smoke_uses_guest_billboard_angles_only_for_flagged_actors(self):
        actor=dict(id='actor',guest_address=0,model=0,angles=[5,60,70],position=[1,2,3])
        ram=bytes(0x60)
        camera=[10,100,2]
        self.assertEqual(part_pose(ram,actor,0,camera)['rotation'],sum(rotation(actor['angles']),[]))
        actor['flags']=0x8001
        self.assertEqual(part_pose(ram,actor,0,camera)['rotation'],sum(rotation([-5,-984,2045]),[]))


if __name__=='__main__':unittest.main()
