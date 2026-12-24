"""Synthetic bridge safety tests: no emulator, network, keys or user files."""
import base64
import io
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import threading
import time
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from guest_memory import SnapshotError
from input_lease import InputLease,KeyboardOutput,canonical
from live_api import LiveAPI,NotReady
from live_bridge import Layout,PoseFeed,Session,Shelf,atomic_json
from original_view import NOTHING,OriginalView
from clock_shared import now_ns


def metadata():
    return {"executable_sha256":"9eac6e12ab309389bdda019cfa695bfbbc791fbda1a4634464a444fce35165d1",
            "physical_ram_base":0,"ram_size":16777216,"pointer_bias":0,
            "objects":[{"index":2,"link_base":0x20000,"physical_base":0x1E1000,"virtual_size":0xCEDC0},
                       {"index":6,"link_base":0x120000,"physical_base":0x2B0000,"virtual_size":0x77B10}]}


class LeaseTests(unittest.TestCase):
    def setUp(self):
        self.directory=tempfile.TemporaryDirectory(prefix="rally-live-tests-")
        self.path=Path(self.directory.name)/"input.json"
        self.lease=InputLease(self.path,"test")
        self.seq=0
    def tearDown(self):self.directory.cleanup()
    def write(self,keys=(),counts=None,focused=True,epoch="test",**fields):
        self.seq+=1
        atomic_json(self.path,{"schema":"screamer-input/v1","epoch":epoch,"seq":self.seq,
                              "focused":focused,"pressed_keys":list(keys),"press_counts":counts or {},**fields})
    def test_fast_released_tap_survives_until_minimum_pulse(self):
        self.write(counts={"enter":1})
        self.assertEqual(self.lease.desired(100),{"enter"})
        self.assertEqual(self.lease.desired(100.05),{"enter"})
        self.assertEqual(self.lease.desired(100.09),set())
    def test_held_key_stale_lease_releases(self):
        self.write(["up"])
        self.assertEqual(self.lease.desired(100),{"up"})
        self.assertEqual(self.lease.desired(100.51),set())
    def test_focus_loss_cancels_held_and_latched_keys(self):
        self.write(["up"],{"enter":1});self.lease.desired(100)
        self.write(focused=False)
        self.assertEqual(self.lease.desired(100.01),set())
    def test_old_bridge_epoch_is_rejected(self):
        self.write(["up"],epoch="previous-process")
        self.assertEqual(self.lease.desired(100),set())
        self.assertIn("epoch",self.lease.error)
    def test_unknown_key_is_rejected_without_partial_input(self):
        self.write(["up","nonexistent"])
        self.assertEqual(self.lease.desired(100),set())
    def test_app_scenery_survives_a_short_hold_but_not_the_original_view(self):
        self.lease.desired(99)
        self.assertFalse(self.lease.draws_scenery(99))
        self.write(native_render_requested=True,native_renderer_ready=True);self.lease.desired(100)
        self.write(native_render_requested=True,native_renderer_ready=False);self.lease.desired(100.1)
        self.assertTrue(self.lease.draws_scenery(100.3))
        self.assertFalse(self.lease.draws_scenery(100.5))
        self.write(native_render_requested=True,native_renderer_ready=True);self.lease.desired(101)
        self.write(native_render_requested=False,native_renderer_ready=False);self.lease.desired(101.1)
        self.assertFalse(self.lease.draws_scenery(101.1))
    def test_own_instruments_are_an_explicit_wish(self):
        self.write();self.lease.desired(100)
        self.assertFalse(self.lease.own_instruments)
        for wish,answer in ((True,True),(1,False),("yes",False),(False,False)):
            self.write(own_instruments=wish);self.lease.desired(100)
            self.assertIs(self.lease.own_instruments,answer)
    def test_pages_are_english_unless_the_app_asks_for_german(self):
        for language,answer in (("de","de"),("fr","en"),(None,"en"),(["de"],"en")):
            self.write(language=language);self.lease.desired(100)
            self.assertEqual((self.lease.language,self.lease.error),(answer,None))
    def test_aliases_and_function_keys_are_canonical(self):
        self.assertEqual(canonical("return"),"enter")
        self.assertEqual(canonical("ctrl"),"lctrl")
        self.assertEqual(canonical("F12"),"f12")


class LayoutTests(unittest.TestCase):
    def test_real_profile_maps_code_and_data(self):
        m=Layout(metadata())
        self.assertEqual(m.link(0x504DC),0x2114DC)
        self.assertEqual(m.to_link(0x2114DC),0x504DC)
    def test_mode_flags_and_race_state_are_distinct_verified_addresses(self):
        from live_bridge import LINK
        self.assertEqual(LINK['flags'],0x1436DC)
        self.assertEqual(LINK['race_state'],0x13146C)
    def test_overlapping_or_outside_ram_maps_rejected(self):
        for field,value in [("physical_base",0x1E1100),("physical_base",0xFFFFFF),("link_base",0x30000)]:
            m=metadata();m["objects"][1][field]=value
            with self.subTest(field=field,value=value),self.assertRaises(SnapshotError):Layout(m)
    def test_wrong_source_profile_and_bias_rejected(self):
        for values in [{"executable_sha256":"0"*64},{"pointer_bias":1}]:
            m=metadata();m.update(values)
            with self.assertRaises(SnapshotError):Layout(m)


class FakeKeys:
    native_keys=True
    def __init__(self):self.calls=[]
    def keys(self,keys):self.calls.append(set(keys))


class KeyboardTests(unittest.TestCase):
    def test_release_once_then_stop_forcing_zero_state(self):
        api=FakeKeys();output=KeyboardOutput(api,None)
        with patch("input_lease.time.monotonic",return_value=100):
            output.send({"up"});output.send(set());output.send(set());output.send(set())
        self.assertEqual(api.calls,[{"up"},set()])
    def test_held_state_renews_engine_watchdog_lease(self):
        api=FakeKeys();output=KeyboardOutput(api,None)
        with patch("input_lease.time.monotonic",return_value=100):output.send({"up"})
        with patch("input_lease.time.monotonic",return_value=100.2):output.send({"up"})
        self.assertEqual(len(api.calls),2)


class BatchTests(unittest.TestCase):
    def test_atomic_batch_rejects_different_address(self):
        api=LiveAPI("http://127.0.0.1:9096")
        result={"ranges":[{"address":101,"size":4,"data":base64.b64encode(b"1234").decode()}]}
        with patch.object(api,"request",return_value=(json.dumps(result).encode(),{})):
            with self.assertRaises(SnapshotError):api.batch([(100,4)],1000)
    def test_atomic_batch_rejects_short_data(self):
        api=LiveAPI("http://127.0.0.1:9096")
        result={"ranges":[{"address":100,"size":4,"data":base64.b64encode(b"123").decode()}]}
        with patch.object(api,"request",return_value=(json.dumps(result).encode(),{})):
            with self.assertRaises(SnapshotError):api.batch([(100,4)],1000)
    def test_only_plain_loopback_origin_allowed(self):
        for address in ["https://127.0.0.1","http://example.org","http://user@localhost","http://localhost/path"]:
            with self.assertRaises(SnapshotError):LiveAPI(address)

    def wait_fixture(self):
        layout=Layout(metadata());feed=PoseFeed(None,layout)
        values={address:bytes(size) for address,size in feed.ranges()};a=feed.address
        values[a['helper']]=b'\x50\xa1'+struct.pack('<I',a['pending'])+bytes.fromhex('83f8037cf658c3')
        values[a['pending']]=struct.pack('<I',4)
        values[a['clocks']]=struct.pack('<2f',1,1.1)
        values[a['track']]=struct.pack('<4I',6,2,0,2)
        values[a['flags']]=struct.pack('<I',0x1)
        info={'stack':{'data':base64.b64encode(struct.pack('<2I',0,layout.link(0x4F793))).decode()}}
        return feed,values,info
    def test_elapsed_three_tick_frame_uses_actual_capture_time(self):
        feed,values,info=self.wait_fixture()
        info.update(frame_sync=True,capture_ns=1_058_000_000)
        feed.api=SimpleNamespace(native_batch=True,batch=lambda *args:(values,info))
        with patch("live_bridge.now_ns",side_effect=[1_000_000_000,1_060_000_000]):
            pose=feed.read()
        self.assertEqual(pose["guest_tick"],4)
        self.assertEqual(pose["sample_monotonic_ns"],1_058_000_000)
        self.assertEqual(feed.last_clock_ns,pose["sample_monotonic_ns"])
        self.assertEqual(feed.last_phase_ns,pose["sample_monotonic_ns"])
    def test_atomic_completed_frame_accepts_elapsed_minimum_ticks(self):
        feed,values,info=self.wait_fixture()
        class API:
            native_batch=True
            def batch(self,*args,**kwargs):return values,info
        feed.api=API()
        self.assertEqual(feed.read()['status'],'race')
    def test_player_telemetry_reads_verified_record_fields(self):
        feed,values,info=self.wait_fixture();raw=bytearray(values[feed.address['cars']])
        struct.pack_into('<f',raw,0x500,80.5);struct.pack_into('<3f',raw,0x55c,100,20,-50)
        struct.pack_into('<f',raw,0xc7c,4321);struct.pack_into('<I',raw,0xc80,3)
        values[feed.address['cars']]=bytes(raw);values[feed.address['step']]=struct.pack('<f',.033)
        class API:
            native_batch=True
            def batch(self,*args,**kwargs):return values,info
        feed.api=API();telemetry=feed.read()['player_telemetry']
        self.assertEqual(telemetry['gear_raw'],3)
        self.assertEqual(telemetry['speed_game_units'],80.5)
        self.assertEqual(telemetry['velocity_world_units_per_second'],[100,20,-50])
    def test_pause_gap_ends_clock_rate_interval_without_losing_unique_states(self):
        feed,values,info=self.wait_fixture()
        class API:
            native_batch=True
            def batch(self,*args,**kwargs):return values,info
        feed.api=API()
        with patch('live_bridge.now_ns',side_effect=[1_000_000_000,1_000_000_000]):feed.read()
        values[feed.address['clocks']]=struct.pack('<2f',1.03,1.13)
        with patch('live_bridge.now_ns',side_effect=[16_000_000_000,16_000_000_000]):feed.read()
        self.assertEqual(feed.unique_clocks,2)
        self.assertEqual(feed.clock_transitions,0)
        self.assertEqual(feed.active_race_ns,0)
        values[feed.address['clocks']]=struct.pack('<2f',1.06,1.16)
        with patch('live_bridge.now_ns',side_effect=[16_030_000_000,16_030_000_000]):feed.read()
        self.assertEqual(feed.unique_clocks,3)
        self.assertEqual(feed.clock_transitions,1)
        self.assertEqual(feed.active_race_ns,30_000_000)
    def test_clock_metric_keeps_jitter_inside_contiguous_active_interval(self):
        feed,values,info=self.wait_fixture()
        class API:
            native_batch=True
            def batch(self,*args,**kwargs):return values,info
        feed.api=API()
        with patch('live_bridge.now_ns',side_effect=[1_000_000_000,1_000_000_000]):feed.read()
        values[feed.address['clocks']]=struct.pack('<2f',1.09,1.19)
        with patch('live_bridge.now_ns',side_effect=[1_110_000_000,1_110_000_000]):feed.read()
        self.assertEqual(feed.active_race_ns,110_000_000)
        self.assertEqual(feed.clock_transitions,1)
    def test_attract_mode_never_reports_player_telemetry(self):
        feed,values,info=self.wait_fixture();values[feed.address['flags']]=struct.pack('<I',0x80)
        class API:
            native_batch=True
            def batch(self,*args,**kwargs):return values,info
        feed.api=API();self.assertIsNone(feed.read()['player_telemetry'])
    def test_legacy_group_keeps_three_tick_boundary_guard(self):
        feed,values,info=self.wait_fixture();info['caller_link']=0x4F793
        class API:native_batch=False
        feed.api=API()
        with patch.object(feed,'_legacy',return_value=(values,info)):
            with self.assertRaises(NotReady):feed.read()


class StateRegressionTests(unittest.TestCase):
    def setUp(self):
        self.directory=tempfile.TemporaryDirectory(prefix="rally-live-state-tests-")
        root=Path(self.directory.name)
        self.session=Session(SimpleNamespace(base_url="http://127.0.0.1:9096",input=root/"input.json",
                    state=root/"state.json",cache_root=root/"cache",extractor_dir=root/"extractor",
                    allow_isr_input=False,hud_profile=None))
        self.session.frame=dict(sequence=7,capture_ns=1_000_000_000)
        self.session.race_epoch="race1"
        self.session.assets={"epoch":"race1","scene":str(root/"world/scene.json"),"cars":str(root/"cars/scene.json")}
        self.pose={"status":"race","flags":0x1,"sample_monotonic_ns":1_000_000_000,
                   "camera":{"position":[0,0,0]},"instances":[]}
    def tearDown(self):self.directory.cleanup()
    def test_paused_or_stale_race_forces_framebuffer(self):
        with patch("live_bridge.now_ns",return_value=1_200_000_000):value=self.session.state(self.pose)
        self.assertEqual(value["status"],"paused")
        self.assertEqual(value["mode"],"framebuffer")
        self.assertFalse(value["assets_ready"])
    @patch("live_bridge.now_ns",return_value=1_410_000_000)
    def test_expired_race_is_distinct_from_an_explicit_pause(self,clock):
        s=self.session
        s.api.frame_sync=True
        v=s.state(self.pose)
        self.assertTrue(v["race_pose_expired"])
        self.assertEqual((v["status"],v["mode"]),("paused","framebuffer"))
        self.assertEqual(v["sample_monotonic_ns"],1_000_000_000)
        self.assertIsNone(v["assets"])
        self.assertNotIn("camera_wait_missed",v)
        self.assertNotIn("hud",v)
        for change in [dict(status="paused"),dict(status="menu"),dict(flags=0x41),
                       dict(flags=0x81),dict(camera=None)]:
            self.assertNotIn("race_pose_expired",s.state(dict(self.pose,**change)))
        for key,value in [("stop",True),("race_epoch","different"),("last_error","bad read")]:
            with patch.object(s,key,value):
                self.assertNotIn("race_pose_expired",s.state(self.pose))
        s.api.frame_sync=False
        self.assertNotIn("race_pose_expired",s.state(self.pose))
    def test_camera_timeout_preserves_source_clock_and_never_publishes_stale_hud(self):
        session=self.session
        session.api.frame_sync=True
        session.frame.update(capture_ns=1_150_000_000)
        session.overlay_metadata=dict(session.frame,complete=True)
        def miss():
            session.feed.not_ready+=1
            raise NotReady("frame wait")
        session.feed=SimpleNamespace(not_ready=0,read=miss)
        with self.assertRaises(NotReady):session.read_pose()
        session.feed=None
        with patch("live_bridge.now_ns",return_value=1_210_800_000):
            value=session.state(self.pose)
            self.assertTrue(value["camera_wait_missed"])
            self.assertEqual(value["sample_monotonic_ns"],1_000_000_000)
            self.assertEqual(value["mode"],"framebuffer")
            self.assertIsNone(value["assets"])
            self.assertNotIn("hud",value)
            for change in (dict(flags=0x40),dict(flags=0x80),dict(status="menu"),dict(camera=None)):
                self.assertNotIn("camera_wait_missed",session.state(dict(self.pose,**change)))
            for field,bad in (("stop",True),("assets",None),("last_error","failed")):
                with patch.object(session,field,bad):
                    self.assertNotIn("camera_wait_missed",session.state(self.pose))
            session.overlay_metadata["complete"]=False
            self.assertNotIn("camera_wait_missed",session.state(self.pose))

    def test_only_synchronized_wait_misses_qualify(self):
        session=self.session
        def changing_scene():raise NotReady("changed owner")
        session.feed=SimpleNamespace(not_ready=0,read=changing_scene)
        session.api.frame_sync=True
        session.wait_missed=True
        with self.assertRaises(NotReady):session.read_pose()
        self.assertFalse(session.wait_missed)
        session.feed.read=lambda:self.pose
        session.wait_missed=True
        self.assertIs(session.read_pose(),self.pose)
        self.assertFalse(session.wait_missed)

    def test_canada_camera_recovered_before_display_pair(self):
        session=self.session
        session.api.frame_sync=True
        session.overlay_metadata=dict(session.frame,complete=True)
        pose=dict(self.pose,sample_monotonic_ns=1_169_000_000)
        with patch("live_bridge.now_ns",return_value=1_170_364_000):
            value=session.state(pose)
            self.assertTrue(value["display_wait_missed"])
            self.assertEqual(value["mode"],"framebuffer")
            self.assertNotIn("hud",value)
            session.overlay_metadata["sequence"]+=1
            self.assertNotIn("display_wait_missed",session.state(pose))
            def refresh(_):
                session.frame.update(sequence=8,capture_ns=1_169_500_000)
                session.overlay_metadata=dict(session.frame,complete=True)
            with patch.object(session,"poll_frame",side_effect=refresh) as poll:
                session.refresh_after_wait()
                session.refresh_after_wait()
                poll.assert_called_once()
            value=session.state(pose)
            self.assertNotIn("display_wait_missed",value)
            self.assertTrue(value["assets_ready"])
            self.assertEqual(value["sample_monotonic_ns"],pose["sample_monotonic_ns"])

    @staticmethod
    def feed(idle):
        return SimpleNamespace(idle=idle,attempts=0,not_ready=0,unique_clocks=0,active_race_ns=0,clock_transitions=0)

    def test_a_verified_pause_keeps_the_race_and_brings_its_menu(self):
        session=self.session
        pause=dict(screen="pause",rows=[dict(text="Resume")],selected=0)
        session.last_pose=dict(self.pose,race_hud=dict(replay=False),real_clock=20.)
        session.wait_missed=session.input.own_instruments=True
        session.feed=self.feed(lambda:pause)
        with patch("live_bridge.now_ns",return_value=9_000_000_000):
            session.frame["capture_ns"]=8_990_000_000
            session.overlay_metadata=dict(session.frame,complete=True)
            self.assertEqual(session.state()["status"],"paused")
            session.note_idle();value=session.state()
            self.assertEqual((value["status"],value["mode"],value["menu"]),("race","race",pause))
            self.assertEqual(value["sample_monotonic_ns"],9_000_000_000)
        # Without the app's own instruments, or without a pause, nothing changes.
        for change in (lambda:setattr(session.input,"own_instruments",False),lambda:setattr(session,"wait_missed",False),
                       lambda:setattr(session,"feed",self.feed(lambda:"loading"))):
            session.input.own_instruments=session.wait_missed=True
            session.feed=self.feed(lambda:pause)
            session.last_pose=before=dict(self.pose,race_hud=dict(replay=False));change();session.note_idle()
            self.assertIs(session.last_pose,before)

    def test_menus_reach_an_app_that_draws_them(self):
        session=self.session
        menu=dict(screen="tracks",track=4)
        pose=dict(self.pose,status="menu",camera=None,menu=menu)
        with patch("live_bridge.now_ns",return_value=1_010_000_000):
            self.assertIsNone(session.state(pose)["menu"])
            session.input.own_instruments=True
            self.assertEqual(session.state(pose)["menu"],menu)
            self.assertEqual(session.state(dict(pose,menu=None))["menu"]["screen"],"picture")
            self.assertEqual(session.state(dict(self.pose,flags=0xA0))["menu"]["screen"],"picture")
            # The menus keep the flag of a race on a split screen until the next one.
            after=session.state(dict(pose,flags=0x41))
            self.assertEqual((after["menu"],after["is_split_screen"]),(menu,False))
            during=session.state(dict(self.pose,flags=0x41))
            self.assertEqual((during["menu"],during["is_split_screen"]),(None,True))
            # A race that has just begun may still need its HD view.
            for clock,shown in ((.5,"loading"),(3.1,None),(-1.,None)):
                page=session.state(dict(self.pose,real_clock=clock,track_id=1))["menu"]
                self.assertEqual(page and page["screen"],shown)
        # It leaves in time, too, if nothing follows the first pose of a race.
        for later,shown in ((2_000_000_000,"loading"),(4_000_000_000,None)):
            with patch("live_bridge.now_ns",return_value=1_000_000_000+later):
                page=session.state(dict(self.pose,real_clock=.6,track_id=1))["menu"]
                self.assertEqual(page and page["screen"],shown)

    def test_german_pages_leave_the_stored_ones_as_they_are(self):
        session=self.session;session.input.own_instruments=True;session.input.language="de"
        pose=dict(self.pose,status="menu",camera=None,menu=dict(screen="tracks",title="Track",track=4))
        with patch("live_bridge.now_ns",return_value=1_010_000_000):
            self.assertEqual(session.state(pose)["menu"]["title"],"Strecke")
            self.assertEqual(pose["menu"]["title"],"Track")
            self.assertIsNone(session.state(dict(self.pose,flags=0x41))["menu"])
            session.notice=lambda *_:"Preparing the HD view\u2026"
            self.assertEqual(session.state(pose)["renderer_notice"],"Die HD-Ansicht wird vorbereitet \u2026")

    def test_menus_are_tidied_once_and_only_for_an_app_that_draws_them(self):
        session=self.session;session.layout=object();calls=[]
        for answers,tidy,tries in (([True],True,1),([False],False,1),([OSError("busy"),True],True,2),([OSError("gone")]*99,False,20)):
            session.feed=SimpleNamespace(menus=SimpleNamespace(tidy=False));session.tidy_tries=0;session.input.own_instruments=False;calls.clear();left=list(answers)
            def answer(api,layout):
                calls.append(layout);value=left.pop(0)
                if isinstance(value,Exception):raise value
                return value
            with patch("menu_cleanup.apply",answer),patch("builtins.print"):
                session.tidy_menus();self.assertEqual(calls,[])
                session.input.own_instruments=True
                for _ in range(40):session.tidy_menus()
            self.assertEqual((session.feed.menus.tidy,len(calls)),(tidy,tries))

    def test_leaving_the_pause_without_a_race_shows_that_it_loads(self):
        session=self.session
        pause=dict(screen="pause",rows=[dict(text="Exit")],selected=0)
        state=[pause]
        session.last_pose=dict(self.pose,race_hud=dict(replay=False),real_clock=20.,track_id=5)
        session.wait_missed=session.input.own_instruments=True
        session.feed=self.feed(lambda:state[0])
        with patch("live_bridge.now_ns") as clock:
            clock.return_value=5_000_000_000;session.note_idle()
            state[0]="loading"
            clock.return_value=5_070_000_000;session.note_idle()    # resuming takes one missed frame at most
            self.assertEqual((session.last_pose["status"],session.last_pose["menu"]),("race",pause))
            for clock.return_value in (5_200_000_000,5_300_000_000):session.note_idle()
            value=session.state()
            self.assertEqual((value["status"],value["mode"],value["menu"]["title"]),("menu","framebuffer","Arizona"))

    def test_pages_stay_while_the_original_changes_over(self):
        session=self.session
        known,unknown=dict(screen="name"),dict(screen="picture")
        def shown(at,menu,status="menu"):
            pose=dict(self.pose,status=status,menu=menu,sample_monotonic_ns=at*1_000_000);session.note_page(pose);return pose["menu"]
        self.assertEqual(shown(100,unknown),unknown)
        self.assertEqual(shown(200,known),known)
        self.assertEqual(shown(1800,unknown),known)
        self.assertEqual(shown(2300,unknown),unknown)
        self.assertEqual(shown(2400,unknown),unknown)
        self.assertIsNone(shown(2500,None,"race"))

    def test_a_car_page_brings_its_stage(self):
        session=self.session
        session.input.own_instruments=True
        pose=dict(self.pose,status="menu",camera=None,menu=dict(screen="cars",track=4,stage=1))
        with patch("live_bridge.now_ns") as clock:
            clock.return_value=1_010_000_000
            self.assertEqual(session.state(pose)["mode"],"framebuffer")     # not decoded yet
            session.show.assets=dict(epoch="show",world_scene="w",cars_scene="c")
            session.show.cars=[dict(id=name,name=name,model=7+n,position=[0,0,0],rotation=[n]*9,parts=[])
                               for n,name in enumerate(("show:0","show:1","table:0","shadow:0"))]
            value=session.state(pose)
            self.assertEqual((value["mode"],value["assets"],value["sample_monotonic_ns"]),("stage",session.show.assets,1_010_000_000))
            self.assertEqual([item["id"] for item in value["instances"]],["show:1","table:0","shadow:0"])
            self.assertEqual(value["instances"][1]["rotation"],[2]*9)
            first=value["instances"][0]["rotation"]
            clock.return_value=1_510_000_000
            self.assertNotEqual(session.state(pose)["instances"][0]["rotation"],first)
            pose["menu"]=dict(screen="cars",track=4,stage=0)
            self.assertEqual(session.state(pose)["instances"][0]["rotation"],first)
            # Every other menu only gets the cars loaded in time.
            pose["menu"]=dict(screen="main",track=4)
            value=session.state(pose)
            self.assertEqual((value["mode"],value["assets"]["epoch"],value["instances"]),("framebuffer","show",[]))
            # Time goes on when the first pose of a race is a little older.
            self.assertEqual(session.state(dict(self.pose,sample_monotonic_ns=1_500_000_000))["sample_monotonic_ns"],1_510_000_000)
            session.menu_sample=0
            self.assertEqual(session.state(dict(self.pose,sample_monotonic_ns=1_500_000_000))["sample_monotonic_ns"],1_500_000_000)

    def test_loading_and_films_follow_the_last_menu(self):
        session=self.session
        session.wait_missed=session.input.own_instruments=True
        session.last_pose=dict(self.pose,status="menu",menu=dict(screen="cars",track=1),sample_monotonic_ns=5)     # up for a while
        session.finished=1_000_000_000
        state=[None]
        session.feed=self.feed(lambda:state[0])
        with patch("live_bridge.now_ns") as clock:
            clock.return_value=2_000_000_000;session.note_idle()
            self.assertEqual(session.last_pose["menu"]["screen"],"cars")
            clock.return_value=3_100_000_000;session.note_idle()
            self.assertEqual(session.last_pose["menu"]["screen"],"picture")
            session.last_pose=dict(self.pose,status="menu",menu=dict(screen="cars",track=1));state[0]="loading"
            for clock.return_value in (3_200_000_000,3_300_000_000):session.note_idle()
            page=session.last_pose["menu"]
            self.assertEqual((page["screen"],page["title"]),("loading","Sweden"))
            self.assertEqual(session.state()["status"],"menu")

    def test_attract_race_preserves_original_framebuffer(self):
        self.pose["flags"]=0xA0
        with patch("live_bridge.now_ns",return_value=1_010_000_000):value=self.session.state(self.pose)
        self.assertEqual(value["status"],"attract")
        self.assertEqual(value["mode"],"framebuffer")
        self.assertFalse(value['diagnostic_native_attract'])
    def test_explicit_diagnostic_attract_native_remains_labelled_and_disables_input(self):
        root=Path(self.directory.name)
        session=Session(SimpleNamespace(base_url='http://127.0.0.1:9096',input=root/'input.json',
            state=root/'state.json',cache_root=root/'cache',extractor_dir=root/'extractor',
            allow_isr_input=False,hud_profile=None,diagnostic_native_attract=True))
        session.frame=self.session.frame
        session.race_epoch=self.session.race_epoch;session.assets=self.session.assets
        self.pose['flags']=0x80
        with patch('live_bridge.now_ns',return_value=1_010_000_000):value=session.state(self.pose)
        self.assertEqual(value['status'],'attract')
        self.assertTrue(value['is_attract'])
        self.assertEqual(value['mode'],'race')
        self.assertTrue(value['assets_ready'])
        self.assertTrue(value['diagnostic_native_attract'])
        self.assertEqual(value['input']['method'],'disabled-read-only-diagnostic')
        self.assertEqual(value['metrics']['distinct_race_clock_states'],0)
    def test_explicit_diagnostic_stale_attract_still_falls_back(self):
        self.session.diagnostic_native_attract=True;self.pose['flags']=0x80
        with patch('live_bridge.now_ns',return_value=1_200_000_000):value=self.session.state(self.pose)
        self.assertEqual(value['status'],'attract')
        self.assertEqual(value['mode'],'framebuffer')
        self.assertFalse(value['assets_ready'])
    def test_only_current_paired_display_can_supply_hud(self):
        s=self.session
        s.overlay_metadata=dict(s.frame)
        s.overlay_raw=b'overlay'
        with patch.object(s.hud_publisher,'publish',return_value={'complete':True}) as publish, \
                patch('live_bridge.now_ns',return_value=2_000_000_000):
            pose=dict(self.pose,sample_monotonic_ns=1_990_000_000)
            for stamp in (0,None,True,1_000_000_000,2_000_000_001):
                s.frame['capture_ns']=stamp
                s.overlay_metadata=dict(s.frame)
                value=s.state(pose)
                self.assertEqual(value['mode'],'framebuffer')
                self.assertNotIn('hud',value)
            s.frame.update(sequence=8,capture_ns=1_850_000_000)
            for mismatch in (dict(sequence=7),dict(capture_ns=1_850_000_001)):
                s.overlay_metadata=dict(s.frame,**mismatch)
                self.assertNotIn('hud',s.state(pose))
            publish.assert_not_called()
            s.overlay_metadata=dict(s.frame)
            self.assertTrue(s.state(pose)['hud']['complete'])
            publish.assert_called_once()

    def test_the_app_gets_the_instruments_only_when_it_draws_them(self):
        s=self.session
        s.overlay_raw=b'paired'
        s.overlay_metadata=dict(s.frame,complete=True)
        values=dict(place=2,replay=False,camera=None)
        pose=dict(self.pose,race_hud=values)
        with patch("live_bridge.now_ns",return_value=1_020_000_000),patch.object(s.hud_publisher,'publish') as publish:
            publish.side_effect=lambda *_,**options:dict(complete=True,cut=options)
            def drawn(**change):
                """The app's own values, and whether the original's picture is cut into layers for it."""
                state=s.state(dict(pose,**change));cut=state["hud"].get("cut")
                self.assertTrue(state["hud"]["complete"])
                self.assertEqual(state["race_hud"] is None and state["race_huds"] is None,cut is not None and cut["instruments"])
                return state["race_hud"] or state["race_huds"],None if cut is None else cut["replay"]
            self.assertEqual(drawn(),(None,False))
            s.input.own_instruments=True
            self.assertEqual(drawn(),(values,None))
            # The original label stays only for a camera without a known name.
            replay=dict(values,replay=True)
            self.assertEqual(drawn(race_hud=replay),(replay,True))
            self.assertEqual(drawn(race_hud=dict(replay,camera="Back"))[1],None)
            # Without values, as after the finish, the original picture has them.
            self.assertEqual(drawn(race_hud=None),(None,False))
            split=dict(flags=0x41,second_camera={"position":[2,3,4]})
            self.assertEqual(drawn(race_hud=None,**split),(None,False))
            both=[dict(player=1),dict(player=2)]
            self.assertEqual(drawn(race_hud=None,race_huds=both,**split),(both,None))
            # A pause has a page of its own in the middle, with its keys below.
            both=[dict(player=n,place=n,name="ABC",course=[1],leader="scene:7",messages=dict(gap=1.5,turn=2)) for n in (1,2)]
            paused=drawn(race_hud=None,race_huds=both,menu=dict(screen="pause"),**split)[0]
            self.assertEqual([(p["place"],p["name"],p["course"],p["leader"],p["messages"]["gap"],p["messages"]["turn"]) for p in paused],
                             [(1,None,[],None,None,None),(2,None,[],None,None,None)])
            self.assertEqual(both[0]["name"],"ABC")
            self.assertIsNone(s.state(dict(pose,status="paused"))["race_hud"])

    def test_the_original_stops_drawing_only_behind_a_race_that_the_app_draws(self):
        s=self.session;calls=[]
        class API:
            requests=received_bytes=0;frame_sync=True
            def replace(self,address,old,new):calls.append((address,old,new));return True
        s.api,s.view=API(),OriginalView(SimpleNamespace(link=lambda address,size:address))
        s.input.native_requested,s.input.own_instruments,s.input.original_unseen=True,True,True
        s.overlay_raw,s.overlay_metadata=b'paired',dict(s.frame,complete=True)
        pose=dict(self.pose,race_hud=dict(replay=False,camera=None),mirror_enabled=True,camera_mode=0)
        def go(at,stamp=1_010_000_000,**change):
            s.input.native_seen=at;s.last_pose=dict(pose,**change)
            with patch("live_bridge.now_ns",return_value=stamp),patch.object(s.hud_publisher,"publish",return_value=dict(complete=True)):
                state=s.state();s.direct_view(at)
            return state,s.view.hidden
        self.assertFalse(go(10)[1]);self.assertFalse(go(10.4)[1])     # it settles first
        self.assertTrue(go(10.6)[1])
        self.assertEqual([(hex(at),new) for at,_,new in calls],[("0x34a81",NOTHING),("0x34a8d",NOTHING)])
        # From now on nobody fetches pictures, and an old one is no reason to give up.
        with patch("live_bridge.paired_display",side_effect=AssertionError):s.poll_frame(1e9)
        state,_=go(12,stamp=5_010_000_000,sample_monotonic_ns=5_000_000_000)
        self.assertEqual((state["mode"],state["original_hidden"],state["hud"]["complete"],state["hud"]["instruments"]),("race",True,True,False))
        self.assertEqual(len(state["hud"]["rects"]),1)
        # Every wish for the original picture brings it back at once: another
        # view, an app without instruments of its own, a race that is over.
        for undo in (lambda:setattr(s.input,"original_unseen",False),lambda:setattr(s.input,"own_instruments",False),
                     lambda:setattr(s.input,"native_requested",False)):
            s.view.hidden=True;s.whole_since=0;undo()
            self.assertFalse(go(20)[1]);self.assertEqual(calls[-1][2],bytes.fromhex("e8f2420400"))
            s.input.native_requested=s.input.own_instruments=s.input.original_unseen=True
        s.view.hidden=True;s.whole_since=0
        self.assertFalse(go(30,status="menu",race_hud=None)[1])
        s.view.hidden=True;s.whole_since=0
        self.assertFalse(go(31,race_hud=dict(replay=True,camera=None))[1])      # its label is still the original's
        s.last_pose=pose
        with patch("live_bridge.now_ns",return_value=s.view.returned+1_000_000):self.assertTrue(s.state()["original_hidden"])
        with patch("live_bridge.now_ns",return_value=s.view.returned+200_000_000):self.assertFalse(s.state()["original_hidden"])

    def test_another_program_keeps_its_drawing(self):
        written=[]
        class API:
            def replace(self,address,old,new):
                if address==0x34A8D:return False
                written.append(new);return True
        view=OriginalView(SimpleNamespace(link=lambda address,size:address))
        with patch("sys.stdout",io.StringIO()):view.show(API(),False,1)
        self.assertEqual((view.hidden,view.unknown,written),(False,True,[NOTHING,bytes.fromhex("e82a440400")]))
        view.show(None,False,2)         # and it is left alone from now on

    def test_two_cameras_need_a_complete_matching_overlay(self):
        s=self.session
        s.overlay_raw=b'paired'
        s.overlay_metadata=dict(s.frame,complete=True)
        pose=dict(self.pose,flags=0x41,mirror_enabled=True,second_camera={"position":[2,3,4]})
        with patch("live_bridge.now_ns",return_value=1_020_000_000),patch.object(s.hud_publisher,'publish') as publish:
            publish.return_value={"complete":True}
            state=s.state(pose)
            self.assertEqual(state["mode"],"race")
            self.assertEqual(state["second_camera"],pose["second_camera"])
            self.assertFalse(publish.call_args.kwargs["mirror_enabled"])
            self.assertFalse(publish.call_args.kwargs["edge_anchors"])
            for change in (dict(complete=False),dict(sequence=9),dict(capture_ns=1)):
                s.overlay_metadata=dict(dict(s.frame,complete=True),**change)
                state=s.state(pose)
                self.assertEqual(state["mode"],"framebuffer")
                self.assertIsNone(state["second_camera"])
            self.assertEqual(publish.call_count,1)

    def test_split_screen_keeps_both_views_even_with_complete_cached_hud(self):
        s=self.session
        s.overlay_metadata=dict(s.frame,complete=True)
        s.overlay_raw=b'single'
        s.diagnostic_native_attract=True
        with patch('live_bridge.now_ns',return_value=1_020_000_000),patch.object(s.hud_publisher,'publish') as publish:
            for flags in (0x40,0x41,0xc0):
                value=s.state(dict(self.pose,flags=flags))
                self.assertTrue(value['is_split_screen'])
                self.assertEqual(value['mode'],'framebuffer')
                self.assertIs(value['framebuffer'],s.frame)
                self.assertIsNone(value['assets'])
                self.assertNotIn('hud',value)
            publish.assert_not_called()

    def test_fresh_race_publishes_canonical_asset_keys(self):
        with patch("live_bridge.now_ns",return_value=1_010_000_000):value=self.session.state(self.pose)
        self.assertEqual(value["mode"],"race")
        self.assertEqual(value["assets"]["world_scene"],self.session.assets["scene"])
        self.assertEqual(value["assets"]["cars_scene"],self.session.assets["cars"])
    def test_notice_explains_why_a_race_shows_the_original_picture(self):
        s=self.session
        def notice(pose=None,stamp=1_010_000_000):
            with patch("live_bridge.now_ns",return_value=stamp):return s.state(pose)["renderer_notice"]
        self.assertIsNone(notice(self.pose))
        self.assertIsNone(notice(self.pose,stamp=1_200_000_000))  # paused, HD is ready
        s.assets=None
        self.assertIn("Preparing",notice(self.pose))
        self.assertIn("Preparing",notice(self.pose,stamp=1_200_000_000))
        self.assertIsNone(notice(dict(self.pose,flags=0x81)))  # demonstration
        self.assertIsNone(notice(dict(self.pose,status="menu")))
        s.assets={"epoch":"an earlier race"}
        self.assertIn("Preparing",notice(self.pose))
        s.jobs.error="Asset extraction exited 1"
        self.assertIn("could not be prepared",notice(self.pose))
        s.race_epoch=None
        self.assertIsNone(notice(self.pose))
    def test_lasting_read_errors_are_shown_and_logged_once(self):
        s=self.session;s.assets=None;now=time.monotonic()
        log=io.StringIO()
        with patch("sys.stdout",log):
            s.last_error="Frame capture timestamp is outside the request"
            s.note_error(now-1)
            self.assertIn("Preparing",s.state(self.pose)["renderer_notice"])
            s.error_since=now-4;s.note_error(now);s.note_error(now+1)
            self.assertIn("outside the request",s.state(self.pose)["renderer_notice"])
            self.assertIn("outside the request",s.state({"status":"loading"})["renderer_notice"])
            frame,s.frame=s.frame,None  # still starting, nothing to explain yet
            self.assertIsNone(s.state({"status":"loading"})["renderer_notice"])
            s.frame=frame
            # A single good reading ends it.
            s.last_error=None;s.note_error(now+2)
            self.assertIsNone(s.state({"status":"menu"})["renderer_notice"])
        self.assertEqual(log.getvalue().count("outside the request"),1)
    def test_scenery_is_hidden_only_while_the_app_draws_the_race(self):
        s=self.session
        s.input.native_requested,s.input.native_seen=True,50
        def hidden(pose,now=50.1,stamp=1_010_000_000):
            with patch("live_bridge.now_ns",return_value=stamp):s.state(pose)
            return s.unseen_scenery(now)
        self.assertEqual(hidden(self.pose),(159,32,483,120))
        self.assertIsNone(hidden(self.pose,stamp=1_200_000_000))  # paused
        self.assertIsNone(hidden(dict(self.pose,flags=0x81)))  # demonstration
        self.assertIsNone(hidden(self.pose,now=51))  # the app fell silent
        s.overlay_raw,s.overlay_metadata=b'paired',dict(s.frame,complete=True)
        with patch.object(s.hud_publisher,'publish',return_value={'complete':True}):
            split=dict(self.pose,flags=0x41,second_camera={"position":[2,3,4]})
            self.assertIsNone(hidden(split))
            self.assertIsNotNone(hidden(self.pose))
            s.keyboard.held={"escape"}
            self.assertIsNone(hidden(self.pose))
            s.keyboard.held=set();s.input.native_seen=51
            self.assertIsNone(hidden(self.pose,now=51))
            self.assertIsNotNone(hidden(self.pose,now=51.2))
    def test_duplicate_completed_state_retains_first_pose_timestamp(self):
        pose=dict(self.pose,frame_clock_bits='clock1',scene_key=(2,0,2),camera_owner=0x300000)
        self.assertTrue(self.session.retain_pose(pose))
        duplicate=dict(pose,sample_monotonic_ns=1_010_000_000,acquisition_ms=2)
        self.assertFalse(self.session.retain_pose(duplicate))
        self.assertIs(self.session.last_pose,pose)
        self.assertEqual(self.session.pose_sequence,1)
        with patch('live_bridge.now_ns',return_value=1_020_000_000):state=self.session.state()
        self.assertEqual(state['sample_monotonic_ns'],1_000_000_000)
        self.assertEqual(state['published_monotonic_ns'],1_020_000_000)
        advanced=dict(duplicate,frame_clock_bits='clock2')
        self.assertTrue(self.session.retain_pose(advanced))
        self.assertEqual(self.session.pose_sequence,2)
    def test_results_over_a_race_that_stands_still_stay_current(self):
        # The original draws on after a replay, but its clocks have stopped.
        session=self.session
        result=dict(screen="result",choice=0)
        pose=dict(self.pose,frame_clock_bits='clock1',scene_key=(2,0,2),camera_owner=0x300000,menu=result)
        def again(at,**change):
            session.retain_pose(dict(pose,sample_monotonic_ns=at*1_000_000,**change));return session.last_pose["sample_monotonic_ns"]//1_000_000
        session.input.own_instruments=True
        self.assertEqual([again(1000),again(1030),again(1080)],[1000,1000,1000])    # between two steps of a race that goes on
        self.assertEqual([again(1090),again(1100)],[1090,1100])
        self.assertEqual(session.pose_sequence,1)
        self.assertEqual([again(1130,frame_clock_bits='clock2'),again(1160,frame_clock_bits='clock2')],[1130,1130])
        # Whoever draws the original instruments sees the original results, too.
        session.input.own_instruments=False
        self.assertEqual(again(1500,frame_clock_bits='clock2'),1130)
        session.input.own_instruments=True
        self.assertEqual([again(1600,menu=None),again(1900,menu=None)],[1600,1600])
    def test_scene_or_camera_owner_change_starts_a_new_pose_identity(self):
        pose=dict(self.pose,frame_clock_bits='clock1',scene_key=(2,0,2),camera_owner=0x300000)
        self.session.retain_pose(pose)
        self.assertTrue(self.session.retain_pose(dict(pose,scene_key=(3,0,2))))
        self.assertTrue(self.session.retain_pose(dict(pose,camera_owner=0x310000)))
    def test_a_slow_disk_delays_no_step(self):
        written,slow=[],threading.Event()
        def disk(path,data):
            slow.wait(5);written.append(data)
        session=self.session
        session.channel=SimpleNamespace(send=lambda data:True,close=lambda:None)
        with patch('live_bridge.atomic_bytes',disk):
            session.shelf=Shelf(session.args.state)
            began=time.monotonic()
            for n in range(5):
                session.last_error=str(n)               # something new each time
                session.publish(100.+2*n)
            self.assertLess(time.monotonic()-began,1)
            slow.set();session.shelf.close()
        # The first one was under way, and of the others the newest is enough.
        errors=[json.loads(data)["error"] for data in written]
        self.assertEqual(errors[-1],"4");self.assertLessEqual(len(errors),2)
        self.assertFalse(session.shelf.thread.is_alive())
        # Without a connection the file is all that the app has.
        session.channel=SimpleNamespace(send=lambda data:False)
        session.last_error="now";session.publish(200.)
        self.assertEqual(json.loads(Path(session.args.state).read_text())["error"],"now")
    def test_timestamp_clock_is_shared_across_processes(self):
        before=now_ns()
        command=[sys.executable,"-c",f"import sys;sys.path.insert(0,{str(Path(__file__).resolve().parent)!r});from clock_shared import now_ns;print(now_ns())"]
        child=int(subprocess.check_output(command,text=True).strip())
        after=now_ns()
        self.assertLessEqual(before,child)
        self.assertLessEqual(child,after)


if __name__=="__main__":unittest.main(verbosity=2)
