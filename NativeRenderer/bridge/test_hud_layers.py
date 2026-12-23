import tempfile
import unittest
from pathlib import Path
from hud_layers import HudPublisher,split_overlay,mirror_rectangle


def image(points):
    data=bytearray(640*480*4)
    for x,y,bgra in points:data[(y*640+x)*4:(y*640+x+1)*4]=bytes(bgra)
    return bytes(data)


def recover(layers):
    result=bytearray(640*480*4);coverage=set()
    for layer in layers:
        w=layer['width'];raw=layer['pixels']
        for y in range(layer['height']):
            for x in range(w):
                at=(y*w+x)*4
                if not raw[at+3]:continue
                point=(layer['x']+x,layer['y']+y)
                if point in coverage:raise AssertionError('Duplicate alpha source pixel')
                coverage.add(point)
                dest=(point[1]*640+point[0])*4;result[dest:dest+4]=raw[at:at+4]
    return bytes(result),coverage


class ExactCoverage(unittest.TestCase):
    def test_source_pixels_survive_once_with_no_world_background(self):
        raw=image([(20,10,(34,56,78,255)),(600,20,(13,26,39,255)),(600,430,(7,210,7,255)),(300,20,(255,0,10,255))])
        layers,info=split_overlay(raw)
        rebuilt,coverage=recover(layers)
        self.assertEqual(rebuilt,raw);self.assertEqual(len(coverage),4)
        self.assertEqual({v['anchor'] for v in layers},{'left','right','center'})
        self.assertEqual(info['anchor_policy'],'verified-edge-regions')
    def test_messages_and_car_labels_leave_the_instruments_at_the_edges(self):
        # A turn arrow, a two-line message and a label above another car.
        extras=[(x,y,(4,5,6,255)) for x,y in ((300,150),(200,50),(440,60),(260,90),(100,250),(470,290))]
        instruments=[(20,10,(0,20,70,255)),(20,150,(9,9,9,255)),(600,430,(10,20,30,255)),(600,20,(1,1,1,255))]
        raw=image(extras+instruments);layers,info=split_overlay(raw)
        self.assertEqual({v['anchor']:(v['x'],v['y']) for v in layers},{'left':(20,10),'center':(100,50),'right':(600,20)})
        self.assertEqual(recover(layers)[0],raw);self.assertEqual(info['unmapped_pixels'],6)
        self.assertEqual(info['anchor_policy'],'edges-with-centered-extras')
    def test_a_row_reaching_out_of_an_instrument_is_never_cut(self):
        label=[(x,200,(4,5,6,255)) for x in range(96,128)]
        raw=image(label+[(20,140,(9,9,9,255))]);layers,_=split_overlay(raw)
        self.assertEqual([(v['anchor'],v['x'],v['width']) for v in layers],[('center',96,32),('left',20,1)])
        self.assertEqual(recover(layers)[0],raw)
    def test_two_players_keep_the_original_layout(self):
        raw=image([(20,10,(0,20,70,255)),(600,430,(10,20,30,255))]);layers,info=split_overlay(raw,edge_anchors=False)
        self.assertEqual([v['anchor'] for v in layers],['center']);self.assertEqual(info['anchor_policy'],'center-safe-area')
    def test_conflicting_position_mirror_pixels_do_not_duplicate(self):
        raw=image([(460,50,(100,200,30,255)),(600,50,(40,50,60,255))])
        layers,info=split_overlay(raw,mirror_enabled=True,camera_mode=0)
        self.assertEqual({v['anchor'] for v in layers},{'center','right'})
        self.assertEqual(info['conflicting_anchor_pixels'],1)
        self.assertEqual(recover(layers)[0],raw)
    def test_progress_and_rear_view_share_center_without_reanchoring_position(self):
        raw=image([(350,35,(100,200,30,255)),(161,117,(30,40,50,255)),(600,50,(40,50,60,255))])
        layers,info=split_overlay(raw,mirror_enabled=True,camera_mode=2)
        self.assertEqual(info['anchor_policy'],'verified-edge-regions')
        self.assertEqual({v['anchor'] for v in layers},{'center','right'})
        self.assertEqual(recover(layers)[0],raw)
    def test_wrong_dimensions_and_partial_buffers_are_rejected(self):
        for w,h,data in [(640,480,b''),(1280,720,bytes(1280*720*4))]:
            with self.assertRaises(ValueError):split_overlay(data,w,h)
    def test_full_width_band_stretches_without_reanchoring_other_elements(self):
        points=[(x,479,(0,0,0,255)) for x in range(640)]+[(20,10,(2,3,4,255)),(600,430,(7,8,9,255))]
        raw=image(points);layers,info=split_overlay(raw)
        self.assertEqual({l['anchor'] for l in layers},{'left','right','stretch'})
        self.assertEqual(recover(layers)[0],raw)
        self.assertEqual(info['anchor_policy'],'verified-edge-regions')
    def test_empty_verified_mask_can_be_published_without_fake_rectangle(self):
        layers,info=split_overlay(bytes(640*480*4))
        self.assertEqual(layers,[]);self.assertEqual(info['coverage_pixels'],0)
    def test_incomplete_engine_capability_does_not_claim_complete_hud(self):
        with tempfile.TemporaryDirectory() as d:
            p=HudPublisher(d);raw=image([(600,430,(1,2,3,255))]);m=dict(width=640,height=480,stride=2560,sequence=4)
            self.assertFalse(p.publish(raw,m)['complete'])
    def test_the_app_writes_the_whole_overlay_itself(self):
        raw=image([(20,10,(2,3,4,255)),(600,430,(7,8,9,255)),(300,150,(4,5,6,255))]+[(x,440,(9,9,9,255)) for x in range(40,90)]+
                  [(x,479,(0,0,0,255)) for x in range(640)])
        self.assertEqual(split_overlay(raw,instruments=False)[0],[])
        self.assertEqual(split_overlay(raw,mirror_enabled=True,camera_mode=0,instruments=False)[0],[])
        # A replay keeps the name of its camera, below everything else.
        layers,_=split_overlay(raw,instruments=False,replay=True)
        self.assertEqual([(v['x'],v['y'],v['width'],v['height']) for v in layers],[(40,440,50,1)])
        with tempfile.TemporaryDirectory() as d:
            p=HudPublisher(d);meta=dict(width=640,height=480,stride=2560,sequence=5,complete=True)
            own=p.publish(raw,meta,True,0,instruments=False);original=p.publish(raw,meta,True,0)
            self.assertTrue(own['complete'] and own['verified_empty'] and own['instruments'] is False)
            self.assertEqual(own['rects'],mirror_rectangle(True,0))
            self.assertTrue(original['instruments'] and len(original['layers'])==4)
    def test_mirror_uses_only_exact_verified_viewport(self):
        self.assertEqual(mirror_rectangle(True,0),[dict(x=161,y=34,width=320,height=84,anchor='center')])
        self.assertEqual(mirror_rectangle(False,0),[]);self.assertEqual(mirror_rectangle(True,1),[])
    def test_layout_revision_changes_between_frame_reads(self):
        raw=image([(10,10,(1,2,3,255)),(350,30,(4,5,6,255)),(460,50,(7,8,9,255))]+
                  [(x,479,(0,0,0,255)) for x in range(640)])
        with tempfile.TemporaryDirectory() as d:
            p=HudPublisher(d)
            meta=dict(width=640,height=480,stride=2560,sequence=91,complete=True)
            first=p.publish(raw,meta,True,2)
            second=p.publish(raw,meta,False,2)
            self.assertEqual(first['rects'],mirror_rectangle(True,2))
            self.assertEqual(second['rects'],[])
            self.assertEqual([len(x['layers']) for x in (first,second)],[3,4])
            self.assertEqual(first['sequence'],second['sequence'])
            self.assertNotEqual(first['layer_revision'],second['layer_revision'])
            self.assertFalse({v['path'] for v in first['layers']} & {v['path'] for v in second['layers']})
            self.assertIs(second,p.publish(raw,meta,False,2))

    def test_publisher_uses_complete_files_and_identity(self):
        with tempfile.TemporaryDirectory() as d:
            p=HudPublisher(d);raw=image([(600,430,(1,2,3,255))]);m=dict(width=640,height=480,stride=2560,sequence=4,complete=True)
            j=p.publish(raw,m);self.assertIs(j,p.publish(raw,m))
            layer=j['layers'][0];self.assertEqual(Path(layer['path']).read_bytes(),bytes((1,2,3,255)))
            self.assertTrue(j['complete']);self.assertTrue(layer['premultiplied']);self.assertEqual(j['rects'],[])


if __name__=='__main__':unittest.main()

from overlay_api import paired_display
class PairedAPI(unittest.TestCase):
    def api(self,headers=None,body=None):
        size=640*480*4
        h={'X-Rally-Width':'640','X-Rally-Height':'480','X-Rally-Pitch':'2560','X-Rally-Sequence':'7',
           'X-Rally-Overlay-Offset':str(size),'X-Rally-Overlay-Size':str(size),'X-Rally-Overlay-Format':'bgra8-premultiplied'}
        h.update(headers or {})
        class API:
            def request(self,*args,**kwargs):return body if body is not None else bytes(size*2),h
        return API()
    def test_coherent_pair_has_one_sequence_for_frame_and_alpha(self):
        frame,f,overlay,o=paired_display(self.api());self.assertEqual(len(frame),len(overlay));self.assertEqual(f['sequence'],o['sequence'])
    def test_scenery_is_left_out_only_on_request(self):
        api,paths=self.api(),[]
        answer=api.request
        api.request=lambda method,path,**kwargs:(paths.append(path),answer())[1]
        paired_display(api);paired_display(api,(159,32,483,120))
        self.assertEqual(paths,['/api/v1/rally/frame?include_overlay=1',
            '/api/v1/rally/frame?include_overlay=1&scenery=hidden&mirror=159,32,483,120'])
    def test_pair_size_or_format_mismatch_is_rejected(self):
        for api in [self.api(body=b'1'),self.api({'X-Rally-Overlay-Format':'rgb565'}),self.api({'X-Rally-Overlay-Offset':'5'})]:
            with self.assertRaises(ValueError):paired_display(api)
