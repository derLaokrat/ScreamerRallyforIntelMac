#!/usr/bin/env python3
"""Live, loopback game-state bridge. No physics writes or OS input automation.

The custom engine exposes atomic range reads, normal keyboard events and its
actual cached framebuffer. Stock read/guarded keyboard-table paths are optional
fallbacks. Extraction is performed in a separate low-priority child process.
"""
from __future__ import annotations

import argparse
import base64
from datetime import datetime,timezone
import hashlib
import json
import math
import os
from pathlib import Path
import signal
import struct
import sys
import threading
import time
import urllib.error
import uuid

sys.dont_write_bytecode=True

from asset_jobs import AssetJobs, ShowJob, live_parts
from live_effects import LiveEffects, EffectsSceneChanged
from live_mirror import LiveMirror, FOLLOWED, HEIGHT, MODE, MIRROR_SIZE
from live_display import DISPLAY_MAX_AGE_NS, fresh_display
from channel import Channel
import german
import menu_cleanup
import menu_state
import original_draw_distance
import race_hud
import race_result
import show_stage
import sky_state
from hud_layers import HudPublisher, MIRROR, own_hud
from original_view import OriginalView
from overlay_api import paired_display
from view_visibility import ViewVisibility, VisibilitySceneChanged
from clock_shared import now_ns
from guest_memory import Snapshot, SnapshotError, SUPPORTED_EXECUTABLES
from input_lease import InputLease, KeyboardOutput
from live_api import LiveAPI, NotReady, sample_time_ns
from replay import (ANIMATION_CLOCK, SCENE, VIEW_CAMERAS, CAMERA_STRUCTURE_OFFSET, camera_from_pose,
                    read_instances, rotation)


RAM_SIZE = 16*1024*1024
LINK = {"helper":0x504DC,"pending":0x50512,"clocks":0x1469D0,"track":0x1435BC,
        "flags":0x1436DC,"mirror_enabled":0x131488,"race_state":0x13146C,"player_index":0x1436D4,"cars":0x1296C8,
        "step":0x1469C4,"raw_step":0x1469C8,"rows":0x123720,"models":0x147390,"view":VIEW_CAMERAS,"scene":SCENE}
CAR_SIZE=0xCC8
MAX_CLOCK_INTERVAL_NS=150_000_000
# Observed at 0x1436DC in an original two-player China race (two stacked views).
SPLIT_SCREEN=0x40
NOTICE_AFTER=3.
COUNTDOWN_SHOWN=3.      # seconds of a race in which its loading page may still be up
MENU_LOADS=2.           # a page stays this long while the original changes over or loads
STILL_AFTER_NS=80_000_000    # a race takes a step every 30 ms
CAPTURE_TRIES=60        # four a second, because reading all of the memory slows the game down
TIDY_TRIES=20
SETTLED=.5              # seconds the app draws a race before the original stops doing so
HEARTBEAT=.05           # seconds between two states without anything new
FILE_EVERY=1.           # seconds between two states in the file, once the app gets them directly
# 2379B: a view with this option has half of its 400 rows, less two for the line between them.
OPTIONS,HALF,VIEW_ROWS=0xAE0,0x20,400
SPLIT_ROWS=VIEW_ROWS//2-2


def pair_owner(first,second):
    """Only the two independent, non-overlapping original camera records."""
    return (0x1000<=first<=RAM_SIZE-MODE-4 and 0x1000<=second<=RAM_SIZE-MODE-4
            and abs(first-second)>=MODE+4)


def split_projection(camera,view):
    # Half of the 400 rows occupies 240 display lines. The vertical principal
    # point uses the same SetView truncation as the main and rear grids.
    camera.update(source_view=view,projection_source="Rally stacked 198-row grid",
                  projection=dict(width=640,height=240,fx=256.,fy=307.2,
                                  cx=319.,cy=int(SPLIT_ROWS*.65)*1.2,near=128.))
    return camera


def integer(value):
    result = int(value, 0) if isinstance(value, str) else value
    if not isinstance(result, int) or isinstance(result, bool) or result < 0 or result >= (1<<32):
        raise SnapshotError("Invalid32-bit layout value")
    return result


class Layout:
    """Validated address mapping without requiring a saved RAM image at boot."""
    def __init__(self, metadata):
        if metadata.get("executable_sha256") not in SUPPORTED_EXECUTABLES:
            raise SnapshotError("Unsupported original STRT3FX layout")
        if metadata.get("physical_ram_base", 0) != 0 or metadata.get("ram_size") != RAM_SIZE or metadata.get("pointer_bias", 0) != 0:
            raise SnapshotError("Live prototype requires16MiB flat RAM with zero pointer bias")
        objects = []
        for item in metadata["objects"]:
            link, physical, size = integer(item["link_base"]),integer(item.get("physical_base",item.get("runtime_base"))),integer(item.get("virtual_size",item.get("size")))
            if not size or physical+size > RAM_SIZE or link+size > (1<<32):
                raise SnapshotError("LE mapping exceeds the live RAM range")
            objects.append((link,physical,size))
        if not objects or len(objects)>256:
            raise SnapshotError("Invalid LE object count")
        for column in (0,1):
            ordered=sorted(objects,key=lambda item:item[column])
            if any(a[column]+a[2]>b[column] for a,b in zip(ordered,ordered[1:])):
                raise SnapshotError("Overlapping live LE mappings")
        self.objects,self.metadata=objects,dict(metadata)
        for address in LINK.values():
            self.link(address,4)

    def link(self,address,size=1):
        for link,physical,length in self.objects:
            offset=address-link
            if 0<=offset and size<=length-offset:
                return physical+offset
        raise SnapshotError(f"Unknown link range{address:#x}+{size}")

    def to_link(self,address):
        for link,physical,size in self.objects:
            if physical<=address<physical+size:
                return link+address-physical
        raise SnapshotError("Runtime code pointer lies outside the recognized image")

    def translate_pointer(self,address):
        return integer(address)


def atomic_bytes(path,data):
    path=Path(path);path.parent.mkdir(parents=True,exist_ok=True)
    temporary=path.with_name("."+path.name+f".{os.getpid()}-{threading.get_ident()}.tmp")
    with temporary.open("wb") as output:
        output.write(data)
    os.replace(temporary,path)


class Shelf:
    """Puts the newest state into its file on a thread of its own: a disk can take
    its time, and the next step of the game comes in thirty milliseconds."""
    def __init__(self,path):
        self.path,self.data,self.ready,self.done=path,None,threading.Condition(),False
        self.thread=threading.Thread(target=self.work,name="rally-shelf",daemon=True);self.thread.start()

    def put(self,data):
        with self.ready:self.data=data;self.ready.notify()

    def work(self):
        while True:
            with self.ready:
                self.ready.wait_for(lambda:self.done or self.data is not None)
                if self.data is None:return
                data,self.data=self.data,None
            try:atomic_bytes(self.path,data)
            except OSError:pass     # the app has this state already

    def close(self):
        with self.ready:self.done=True;self.ready.notify()
        self.thread.join(timeout=1)


def atomic_json(path,value):
    atomic_bytes(path,(json.dumps(value,separators=(",",":"),allow_nan=False)+"\n").encode())


class PoseFeed:
    def __init__(self,api,layout,allow_split=False):
        self.allow_split=allow_split
        self.second_owner=None
        self.api,self.layout=api,layout
        self.helper=layout.link(LINK["helper"],13)
        self.address={name:layout.link(value,4) for name,value in LINK.items()}
        self.effects=None;self.car_layout={};self.cars=[];self.camera_address=None;self.owner=None
        self.menus=menu_state.Menus(layout);self.results=race_result.Results(layout)
        self.lap_lengths=[];self.duel=race_hud.Duel()
        self.next_step=False        # wait for a new step instead of asking for the same one again
        self.visibility=ViewVisibility(RAM_SIZE)
        self.mirror=None
        self.epoch_key=None
        self.cache_generation=0
        self.last_clocks=None
        self.unique_clocks=0
        self.first_clock_ns=self.last_clock_ns=None
        self.active_race_ns=0;self.last_phase=None;self.last_phase_ns=None;self.clock_transitions=0
        self.attempts=self.not_ready=0

    def invalidate(self):
        """Drop resolved race pointers so the next read can acquire raw metadata."""
        self.effects=None;self.car_layout={};self.cars=[];self.camera_address=None;self.owner=None;self.epoch_key=None
        self.second_owner=None
        self.visibility.reset()
        self.mirror=None
        self.cache_generation+=1

    def ranges(self):
        a=self.address
        result=[(a["helper"],13),(a["pending"],4),(a["clocks"],8),(a["track"],16),
                (a["flags"],4),(a["mirror_enabled"],4),(a["race_state"],4),(a["player_index"],4),(a["cars"],8*CAR_SIZE),(a["step"],4),(a["raw_step"],4),
                (a["rows"],4),(a["models"],4),(a["view"],4)]
        result.append((self.layout.link(ANIMATION_CLOCK, 4), 4))
        if self.allow_split:result.append((self.layout.link(VIEW_CAMERAS+4,4),4))
        if self.camera_address is not None:
            result += [(self.owner+0xAE4,4),(self.camera_address,24),(a["scene"],(max(int(item["id"].split(":")[1]) for item in self.cars)+1)*28)]
            result.extend(live_parts.ranges(self.cars, self.car_layout))
            if self.effects is not None:
                result.extend(self.effects.ranges())
            result += self.visibility.ranges(self.owner)
            if self.second_owner:
                result.extend([(self.owner+HEIGHT,4),(self.owner+OPTIONS,4),(self.second_owner+HEIGHT,4),
                               (self.second_owner+CAMERA_STRUCTURE_OFFSET,MIRROR_SIZE)])
            elif self.mirror is not None:
                result.extend(self.mirror.ranges())
        result += sky_state.ranges(self.layout)
        result += original_draw_distance.ranges(self.layout,'screamerrally')
        result += race_hud.ranges(self.layout)
        result += self.menus.ranges() if self.last_phase!="race" else self.results.ranges()
        # Two readers may start at the same address. The longer range serves both.
        longest={}
        for address,size in result:longest[address]=max(size,longest.get(address,0))
        return list(longest.items())

    def paired_camera(self,value,data):
        """Use one frame-wait batch for both cameras, followed cars and poses."""
        other=self.second_owner
        if not other or not self.mirror:return None
        raw=data[other+CAMERA_STRUCTURE_OFFSET]
        followed,options,mode=struct.unpack_from("<3I",raw,FOLLOWED-CAMERA_STRUCTURE_OFFSET)
        if (any(struct.unpack("<I",data[owner+HEIGHT])[0]!=VIEW_ROWS for owner in (self.owner,other))
                or not options&struct.unpack("<I",data[self.owner+OPTIONS])[0]&HALF):
            return None
        angles=struct.unpack_from("<3i",raw)
        position=struct.unpack_from("<3i",raw,12)
        primary=struct.unpack("<I",data[self.owner+FOLLOWED])[0]
        if (mode>6 or value["camera_mode"]>6 or primary==followed or
                any(abs(angle)>2048*1024 for angle in angles)):
            return None
        # Resolve the two followed records independently against the same
        # scene and effect roster, even for views showing the player's car.
        hidden=self.mirror._hidden(data,followed)
        if not hidden or not self.mirror._hidden(data,primary):return None
        second=split_projection(camera_from_pose(position,angles),"player_two")
        second.update(camera_mode=mode,hidden_instance_ids=hidden if mode in (2,5) else [])
        return original_draw_distance.attach_camera(second,value["original_draw_distance"])

    def _legacy(self,ranges):
        a=self.address
        before=self.api.marker(a["clocks"],a["pending"],self.helper,self.layout.to_link)
        data={address:self.api.read(address,size) for address,size in ranges}
        after=self.api.marker(a["clocks"],a["pending"],self.helper,self.layout.to_link)
        if (before["clocks"]!=after["clocks"] or before["caller"]!=after["caller"]
                or not 0<=before["pending"]<=after["pending"]<3):
            raise NotReady("Legacy field group crossed a frame/timer boundary")
        return data,{"registers":after["registers"],"caller_link":after["caller"],"atomic_batch":False}

    def read(self):
        self.attempts+=1
        before=now_ns();ranges=self.ranges();racing=self.last_phase=="race"
        try:
            if self.api.native_batch is not False:
                try:
                    after=dict(after=(self.address["clocks"],self.last_clocks)) if self.next_step and racing and self.last_clocks else {}
                    data,info=self.api.batch(ranges,self.helper,**after)
                except urllib.error.HTTPError as error:
                    if error.code not in (404,405):raise
                    data,info=self._legacy(ranges)
            else:
                data,info=self._legacy(ranges)
        except NotReady:
            self.not_ready+=1
            raise
        after=now_ns()
        a=self.address
        # The relocated wait helper's load target must be its own tick counter,
        # and the configured pacing immediate must remain three ticks.
        code=data[a["helper"]]
        if (code[:2]!=b"\x50\xa1" or struct.unpack_from("<I",code,2)[0]!=a["pending"]
                or code[6:]!=bytes.fromhex("83f8037cf658c3")):
            raise SnapshotError("Live guest wait/code guard failed")
        if "caller_link" in info:
            caller=info["caller_link"]
        else:
            raw=base64.b64decode(info["stack"]["data"],validate=True)
            if len(raw)<8:raise SnapshotError("Atomic batch omitted the wait stack")
            caller=self.layout.to_link(struct.unpack_from("<I",raw,4)[0])
        phase="race" if caller==0x4F793 else "menu" if caller==0x4F6F1 else "loading"
        flags_value=struct.unpack("<I",data[a["flags"]])[0]
        metric_phase="attract" if phase=="race" and flags_value&0x80 else phase
        pending=struct.unpack("<I",data[a["pending"]])[0]
        # A single atomic batch in the wait helper is a coherent completed
        # frame even when drawing already consumed the minimum three ticks.
        # Only the multi-request fallback needs remaining idle-time margin.
        if pending>=3 and not self.api.native_batch:raise NotReady("Legacy wait has reached its next simulation step")
        clocks=data[a["clocks"]]
        real_clock,simulation_clock=struct.unpack("<2f",clocks)
        if not all(math.isfinite(value) for value in (real_clock,simulation_clock)):
            raise SnapshotError("Non-finite live game clocks")
        sample_ns=sample_time_ns(info,before,after)
        menu=None
        if phase=="menu":
            if self.last_phase=="race":
                self.last_phase=None        # its variables come with the next reading
                raise NotReady("The race has given way to a menu")
            if "stack" in info:menu=self.menus.read(data,integer(info["stack"]["address"]))
        # Pauses/non-wait phases can yield no accepted reads. Their wall time
        # must not dilute the rate after resuming. Within a contiguous segment
        # retain the entire elapsed interval, including ordinary poll jitter.
        interval=sample_ns-self.last_phase_ns if self.last_phase_ns is not None else 0
        contiguous=(metric_phase=="race" and self.last_phase=="race"
                    and 0<interval<=MAX_CLOCK_INTERVAL_NS)
        if contiguous:self.active_race_ns+=interval
        if metric_phase=="race" and clocks!=self.last_clocks:
            if contiguous:self.clock_transitions+=1
            self.unique_clocks+=1
            self.last_clocks=clocks
            self.last_clock_ns=sample_ns
            if self.first_clock_ns is None:self.first_clock_ns=self.last_clock_ns
        self.last_phase,self.last_phase_ns=metric_phase,sample_ns
        car_count,track,condition,detail=struct.unpack("<4I",data[a["track"]])
        rows=struct.unpack("<I",data[a["rows"]])[0];models=struct.unpack("<I",data[a["models"]])[0]
        owner=struct.unpack("<I",data[a["view"]])[0]
        epoch_key=(track,condition,detail,car_count,rows,models)
        value={"status":phase,"sample_monotonic_ns":sample_ns,"acquisition_ms":(after-before)/1e6,
               "track_id":track,"condition":condition,"detail":detail,"car_count":car_count,
               "scene_key":epoch_key,"camera_owner":owner,"flags":flags_value,
               "cache_generation":self.cache_generation,"mirror_enabled":bool(struct.unpack("<I",data[a["mirror_enabled"]])[0]),"camera_mode":None,
               "race_state":struct.unpack("<I",data[a["race_state"]])[0],
               "guest_tick":pending,"real_clock":real_clock,"simulation_clock":simulation_clock,
               "frame_clock_bits":clocks.hex(),
               "consistency":"atomic-cpu-step-at-frame-wait" if self.api.native_batch else "before-after-wait-and-clock-guard",
               "menu":menu,"camera":None,"mirror_camera":None,"instances":[],"hidden_instance_ids":[]}
        player=struct.unpack("<I",data[a["player_index"]])[0]
        value["animation_clock"] = struct.unpack("<I", data[self.layout.link(ANIMATION_CLOCK, 4)])[0] & 0xffff
        value["sky"]=sky_state.state(self.layout,data)
        value["original_draw_distance"]=original_draw_distance.distance(self.layout,data,'screamerrally')
        value["player_telemetry"]=value["race_hud"]=value["race_huds"]=None
        split=bool(flags_value&SPLIT_SCREEN)
        second=None
        if split and self.allow_split and self.api.native_batch and phase=="race" and not flags_value&0x80:
            candidate=struct.unpack("<I",data[self.layout.link(VIEW_CAMERAS+4,4)])[0]
            if pair_owner(owner,candidate) and 2<=car_count<=6:
                value["second_owner"]=second=candidate
                value["mirror_enabled"]=False
        if self.epoch_key is not None and self.second_owner!=second:
            self.invalidate()
            value["cache_generation"]=self.cache_generation
        if split and not second:
            if self.epoch_key is not None:
                self.invalidate()
                value["cache_generation"]=self.cache_generation
            return value
        if not split and phase=="race" and not flags_value&0x80 and player<min(car_count,8):
            raw=data[a["cars"]];base=player*CAR_SIZE
            speed=struct.unpack_from("<f",raw,base+0x500)[0]
            velocity=list(struct.unpack_from("<3f",raw,base+0x55C))
            position=list(struct.unpack_from("<3f",raw,base+0x52C))
            rpm=struct.unpack_from("<f",raw,base+0xC7C)[0]
            gear=struct.unpack_from("<I",raw,base+0xC80)[0]
            step=struct.unpack("<f",data[a["step"]])[0]
            raw_step=struct.unpack("<f",data[a["raw_step"]])[0]
            if all(math.isfinite(item) for item in [speed,rpm,step,*velocity,*position]) and 0<step<=.25:
                value["player_telemetry"]={"player_index":player,"speed_game_units":speed,
                    "velocity_world_units_per_second":velocity,"position_world_units":position,
                    "engine_rpm":rpm,"gear_raw":gear,"simulation_step_seconds":step,
                    "raw_frame_step_seconds":raw_step if math.isfinite(raw_step) and 0<=raw_step<=10 else None,
                    "source":"original car record; no HUD conversion or synthetic values"}
        if phase!="race" or self.epoch_key is None:
            return value
        if epoch_key!=self.epoch_key or owner!=self.owner:
            self.invalidate();value["cache_generation"]=self.cache_generation
            return value
        value["camera_mode"]=struct.unpack("<I",data[self.owner+0xAE4])[0]
        # After the finish the results take the place of the instruments.
        if racing:value["menu"]=self.results.read(data,data[a["cars"]],car_count,flags_value)
        if not value["menu"]:
            race=self.layout,data,data[a["cars"]],car_count,flags_value
            if second:value["race_huds"]=race_hud.pair(*race,self.lap_lengths,self.duel)
            else:value["race_hud"]=race_hud.read(*race,value["camera_mode"],self.lap_lengths)
        camera_data=data[self.camera_address]
        angles=struct.unpack_from("<3i",camera_data);position=struct.unpack_from("<3i",camera_data,12)
        if any(abs(angle)>2048*1024 for angle in angles):raise NotReady("Camera state is changing")
        value["camera"]=original_draw_distance.attach_camera(camera_from_pose(position,angles),value["original_draw_distance"])
        table=data[a["scene"]]
        for original in self.cars:
            entry=int(original["id"].split(":")[1]);pointer=struct.unpack_from("<I",table,entry*28+12)[0]
            if pointer!=original["guest_address"]:
                self.invalidate()
                raise NotReady("Car table is changing")
            raw=data[pointer];model,flags=struct.unpack_from("<2I",raw)
            if model!=original["model"] or flags&0x8000:
                self.invalidate()
                raise NotReady("Car model is changing")
            item=dict(original);item["position"]=list(struct.unpack_from("<3i",raw,8));item["angles"]=[v%2048 for v in struct.unpack_from("<3i",raw,20)]
            item["rotation"]=rotation(item["angles"]);item["flags"]=flags
            try:
                live_parts.apply_live_fields(item, raw, table, self.car_layout)
            except ValueError as error:
                self.invalidate()
                raise NotReady("Car part data changed; cached scene retired") from error
            value["instances"].append(item)
        absent=[]
        if self.effects is not None:
            try:
                value["instances"].extend(self.effects.poses(data))
                # The ghost drives along only when there is a lap to compare with.
                absent=self.effects.switched_off(data,self.cars)
            except EffectsSceneChanged as error:
                self.invalidate()
                raise NotReady("Effect slots changed during scene transition") from error
        try:
            value["hidden_instance_ids"]=self.visibility.hidden(value["camera_mode"],self.owner,data,table,self.cars)
        except VisibilitySceneChanged:
            self.invalidate()
            raise
        if self.mirror is not None:
            self.mirror.update(value, data)
        for view in (value,value["mirror_camera"]):
            if absent and view:view["hidden_instance_ids"]=[*view["hidden_instance_ids"],*absent]
        if second:
            value["second_camera"]=self.paired_camera(value,data)
            if value["second_camera"]:
                split_projection(value["camera"],"player_one")
            else:
                value["camera"]=None
        return value

    def idle(self):
        """Loading and pausing finish no frames, but a few words tell them apart."""
        if not self.api.native_batch:return None
        data,_=self.api.batch(menu_state.idle_ranges(self.layout),self.helper,wait=False)
        return menu_state.idle(self.layout,data)

    def capture_race(self,value):
        before=now_ns()
        if self.api.native_batch is not False:
            data,info=self.api.batch([(0,RAM_SIZE)],self.helper,full=True)
            ram=data[0]
        else:
            # An atomic stock JSON memory read includes the CPU registers; it
            # must still end in the recognized completed-frame wait phase.
            body,_=self.api.request("GET",f"/api/v1/memory/0/{RAM_SIZE}",headers={"Accept":"application/json"},limit=24*1024*1024,timeout=3)
            result=json.loads(body);pc=int(result["registers"]["eip"])
            if pc not in {self.helper+1,self.helper+6,self.helper+9}:raise NotReady("Full capture is outside the frame wait")
            ram=base64.b64decode(result["memory"]["data"],validate=True)
            info={}
        after=now_ns()
        metadata=dict(self.layout.metadata,ram_sha256=hashlib.sha256(ram).hexdigest(),monotonic_ns=sample_time_ns(info,before,after),
                      captured_utc=datetime.now(timezone.utc).isoformat(),capture_started_monotonic_ns=before,
                      capture_duration_ms=(after-before)/1e6,server_capture_ns=info.get("capture_ns"))
        memory=Snapshot(ram,metadata)
        cars,rejected=read_instances(memory)
        cars=[item for item in cars if item["name"].startswith("auto") and not item["billboard"]]
        second=value.get("second_owner")
        split=bool(memory.rd32(memory.link(LINK["flags"],4))&SPLIT_SCREEN)
        if split!=bool(second):raise NotReady("Race layout changed during capture")
        # Against the clock there is only the ghost, and nobody in a free run.
        fewer=split or bool(value["flags"]&(race_hud.UNRANKED|race_hud.SECTORS))
        expected=value["car_count"] if fewer else 6
        if not 1+split<=expected<=6 or len(cars)!=expected:
            raise NotReady("Race has not finished loading its car roster")
        if fewer:memory.metadata["rally_split_roster"]=expected
        owner=memory.pointer(memory.link(VIEW_CAMERAS,4));camera_address=owner+CAMERA_STRUCTURE_OFFSET
        if not owner or not memory.readable(camera_address,24):raise NotReady("Main camera is not ready")
        if second:
            if (owner!=value["camera_owner"] or not pair_owner(owner,second) or
                    memory.pointer(memory.link(VIEW_CAMERAS+4,4))!=second):
                raise NotReady("Split-screen camera pair changed during capture")
        actual_key=tuple(memory.rd32(memory.link(LINK["track"]+offset,4)) for offset in (4,8,12,0))
        actual_key += (memory.rd32(memory.link(LINK["rows"],4)),memory.rd32(memory.link(LINK["models"],4)))
        if actual_key!=value["scene_key"]:raise NotReady("Race changed while taking its asset capture")
        self.car_layout = live_parts.car_layout(memory, cars, SCENE, LINK["models"])
        self.effects = LiveEffects(memory, "rally")
        self.visibility.prime(memory, owner, self.effects.shadows)
        self.mirror = LiveMirror(memory, "rally", owner, cars, self.effects)
        self.lap_lengths=race_hud.lap_lengths(memory)
        self.second_owner=second
        self.cars,self.owner,self.camera_address,self.epoch_key=cars,owner,camera_address,actual_key
        return memory


class Session:
    error_since=logged_error=None

    def __init__(self,args):
        self.args=args;self.epoch=uuid.uuid4().hex;self.seq=0;self.stop=False
        self.diagnostic_native_attract=bool(getattr(args,"diagnostic_native_attract",False))
        self.api=LiveAPI(args.base_url)
        self.input_api=LiveAPI(args.base_url)
        self.input=InputLease(args.input,self.epoch)
        self.keyboard=KeyboardOutput(self.input_api,None,args.allow_isr_input)
        if self.diagnostic_native_attract:self.keyboard.method="disabled-read-only-diagnostic"
        self.input_error=None;self.input_thread=None
        self.layout=self.feed=None;self.layout_signature=None
        self.jobs=AssetJobs(args.cache_root,args.extractor_dir,getattr(args,"game_root",None))
        self.show=ShowJob(args.cache_root,getattr(args,"game_root",None))
        self.shown=(None,0.);self.menu_sample=0
        # The last known menu, and when a frame was complete or had anything new.
        self.page=None;self.finished=self.moved=0
        self.tidy_tries=0
        self.assets=None;self.race_epoch=None;self.scene_key=None;self.previous_phase="loading"
        self.scene_owner=None;self.scene_cache_generation=None;self.capture_pending=False
        self.previous_attract=True
        self.frame=None;self.last_frame_poll=0;self.last_frame_seq=None
        self.last_layout_check=0;self.last_capture_try=0;self.capture_tries=0;self.last_pose=None
        self.pose_sequence=0
        self.wait_missed=False
        self.started=time.monotonic();self.last_error=None
        self.frame_directory=args.state.parent/"frames"
        self.hud_publisher=HudPublisher(args.state.parent/"hud")
        self.overlay_raw=None;self.overlay_metadata=None;self.overlay_supported=None
        self.presenting=self.drawn=False;self.full_picture_until=0
        # Once the app draws a race by itself, the original need not (original_view.py).
        self.view=None;self.whole_since=None
        self.pressed=threading.Event()
        path=getattr(args,"channel",None)
        self.channel=Channel(path,self.receive) if path else None
        self.shelf=Shelf(args.state) if self.channel else None
        self.published=self.filed=float("-inf");self.published_as=None
        self.hud=json.loads(args.hud_profile.read_text()) if args.hud_profile else None

    def load_layout(self,now):
        if now-self.last_layout_check<.5:return
        self.last_layout_check=now
        try:
            stat=self.args.layout.stat();signature=(stat.st_ino,stat.st_mtime_ns,stat.st_size)
            if signature==self.layout_signature:return
            if stat.st_size>1024*1024:raise SnapshotError("Live layout exceeds1MiB")
            layout=Layout(json.loads(self.args.layout.read_text()))
            self.layout,self.feed=layout,PoseFeed(self.api,layout,allow_split=getattr(self.args,"hd_split",False))
            self.feed.next_step=True;self.view=OriginalView(layout)
            self.keyboard.memory=layout;self.tidy_tries=0
            self.layout_signature=signature;self.scene_key=self.race_epoch=None;self.assets=None
            self.scene_owner=self.scene_cache_generation=None;self.capture_pending=False
        except FileNotFoundError:
            pass

    def tidy_menus(self):
        """Once, as soon as the app draws the menus: take out what leads nowhere."""
        if self.feed.menus.tidy or self.tidy_tries>=TIDY_TRIES or not self.input.own_instruments:return
        self.tidy_tries+=1
        try:
            self.feed.menus.tidy=menu_cleanup.apply(self.api,self.layout)
            if not self.feed.menus.tidy:
                self.tidy_tries=TIDY_TRIES
                print("Another version of the game: its menus stay complete",flush=True)
        except (OSError,ValueError) as error:
            if self.tidy_tries==TIDY_TRIES:print(f"The menus stay complete: {error}",flush=True)

    def unseen_scenery(self,now):
        """The mirror rectangle while the app draws the rest of a race itself.

        Pausing brings the original picture back, so ask for a complete one
        as soon as its key goes down.
        """
        if self.keyboard.held&{"escape","p"}:self.full_picture_until=now+1
        if not self.presenting or not self.input.draws_scenery(now) or now<self.full_picture_until:return None
        x,y,width,height=MIRROR
        return x-2,y-2,x+width+2,y+height+2

    def receive(self,message):
        """The app's keys and wishes, the moment they change."""
        self.input.accept(message);self.pressed.set()

    def direct_view(self,now):
        """Let the original draw a race only while somebody could see it."""
        if not self.view:return
        pose=self.last_pose or {}
        # The label below a replay from an unknown camera is still the original's.
        named=not (pose.get("race_hud") or {}).get("replay") or pose["race_hud"]["camera"]
        whole=(self.drawn and self.input.original_unseen and self.input.own_instruments and self.input.draws_scenery(now)
               and pose.get("status")=="race" and bool(pose.get("race_hud") or pose.get("race_huds") or pose.get("menu")) and named)
        if not whole:self.whole_since=None
        elif self.whole_since is None:self.whole_since=now
        hide=whole and now-self.whole_since>=SETTLED
        if hide or self.view.hidden:self.view.show(self.api,not hide,now_ns())

    def poll_frame(self,now):
        if self.view and self.view.hidden:return    # nobody asks for a picture that is not drawn
        if now-self.last_frame_poll<1/self.args.frame_hz:return
        self.last_frame_poll=now
        try:
            overlay=overlay_metadata=None
            if self.overlay_supported is not False:
                try:
                    data,value,overlay,overlay_metadata=paired_display(self.api,self.unseen_scenery(now))
                    self.overlay_supported=True
                except (KeyError,ValueError,NotReady):
                    # Intro/VGA frames precede Voodoo HUD metadata. Keep probing
                    # on later frames; only an absent endpoint is unsupported.
                    data,value=self.api.frame()
                except urllib.error.HTTPError as error:
                    if error.code in (404,405):self.overlay_supported=False
                    else:raise
            if self.overlay_supported is False:data,value=self.api.frame()
            if value["sequence"]!=self.last_frame_seq:
                path=self.frame_directory/f"frame-{value['sequence']%4}.bgra"
                atomic_bytes(path,data);value["path"]=str(path)
                self.frame=value;self.last_frame_seq=value["sequence"]
                self.overlay_raw,self.overlay_metadata=overlay,overlay_metadata
        except (NotReady,urllib.error.URLError,KeyError,ValueError,OSError):
            pass

    def read_pose(self):
        # Only the synchronized wait may explain a missing camera. Scene
        # invalidation, decoding errors and legacy reads must fall through.
        self.wait_missed=False
        misses=self.feed.not_ready
        try:
            return self.feed.read()
        except NotReady:
            self.wait_missed=self.feed.not_ready!=misses and self.api.frame_sync
            raise

    def refresh_after_wait(self):
        # The camera wait can outlive the display pair fetched before it.
        # Try one normal, rate-limited poll before publishing the new pose.
        now=now_ns()
        if self.frame and (not fresh_display(self.frame,self.overlay_metadata,now)
                           or now-self.frame["capture_ns"]>=DISPLAY_MAX_AGE_NS//2):
            self.poll_frame(time.monotonic())

    def note_page(self,pose):
        """Between two menus the original flies letters around or fades. Keep the last page meanwhile."""
        menu=pose.get("menu")
        if pose["status"]!="menu" or not menu:return
        now=pose["sample_monotonic_ns"]
        if menu["screen"]!="picture":self.page=(menu,now)
        elif self.page and now-self.page[1]<MENU_LOADS*1e9:pose["menu"]=self.page[0]
        else:self.page=None

    def note_idle(self):
        """Without finished frames: a race that is paused, or one that is loading.

        A paused race stands still. Its last pose therefore stays the current one
        for as long as the original shows its pause menu, which the app replaces.
        """
        pose=self.last_pose
        if not pose or not self.wait_missed or not self.input.own_instruments:return
        now=now_ns();status=pose.get("status");menu=pose.get("menu")
        changes={}
        if status=="race":
            if not (pose.get("race_hud") or pose.get("race_huds") or menu) or pose["flags"]&0x80:return
            state=self.feed.idle()
            if isinstance(state,dict):menu=state;self.finished=now
            elif not menu:return
            elif now-self.finished>(150_000_000 if menu["screen"]=="pause" else 600_000_000):
                # Restart and exit leave the pause for a while without any frames,
                # and so does what follows the results.
                menu=menu_state.loading(dict(track=pose.get("track_id")))
                changes=dict(status="menu",camera=None,race_hud=None,race_huds=None)
        elif status=="menu":
            if self.feed.idle()=="loading":menu=menu_state.loading(menu)
            elif now-self.finished>MENU_LOADS*1e9:menu=menu_state.picture()
            else:return
        else:return
        self.last_pose=dict(pose,menu=menu,sample_monotonic_ns=now,**changes)
        self.pose_sequence+=1

    def note_error(self,now):
        """Remember how long a problem has kept the scene away, and log it once."""
        if not self.last_error:
            self.error_since=None
            return
        if self.error_since is None:self.error_since=now
        if now-self.error_since>=NOTICE_AFTER and self.last_error!=self.logged_error:
            self.logged_error=self.last_error
            print(f"No scene for {NOTICE_AFTER:g} seconds: {self.last_error}",flush=True)

    def notice(self,ready,pose):
        """Tell the player why a race still shows the original picture."""
        if ready or self.stop:return None
        if self.frame and self.error_since is not None and time.monotonic()-self.error_since>=NOTICE_AFTER:
            return f"No HD view: {self.last_error}"[:200]
        if pose.get("status")!="race" or pose.get("flags",0)&0x80 or self.race_epoch is None:return None
        if self.jobs.error:return "No HD view: this race could not be prepared"
        if not self.assets or self.assets["epoch"]!=self.race_epoch:return "Preparing the HD view\u2026"
        return None

    def stage(self,menu,now):
        """The cars for the menus, and the scene of a page that shows one of them."""
        assets=self.show.poll()
        if not assets:return {}
        car=menu.get("stage")
        if car is None:
            self.shown=(None,0.)
            return dict(assets=assets)
        if self.shown[0]!=car:self.shown=(car,now)
        return dict(assets=assets,mode="stage",camera=show_stage.camera(bool(menu.get("across") or menu.get("choices"))),
                    instances=show_stage.poses(self.show.cars,car,(now-self.shown[1])/1e9),hidden_instance_ids=[],sky=None)

    def state(self,pose=None):
        now=now_ns();pose=pose or self.last_pose or {}
        phase=pose.get("status","loading" if self.layout else "offline")
        age=(now-pose["sample_monotonic_ns"])/1e9 if pose.get("sample_monotonic_ns") else 0
        attract=bool(pose.get("flags",0)&0x80)
        if phase=="race" and attract:phase="attract"
        if phase=="race" and age>.15:phase="paused"
        # The menus after such a race still have its flag.
        split=pose.get("status")=="race" and bool(pose["flags"]&SPLIT_SCREEN)
        figures=pose.get("race_hud") or pose.get("race_huds")
        hidden=bool(self.view and self.view.hidden)
        complete=bool(self.overlay_metadata and self.overlay_metadata.get("complete") is True)
        # The app replaces the original overlay only while it asks for that, and
        # only with values: without them everything stays in the picture.
        # The results after the finish count as such values, too.
        own_instruments=bool(self.input.own_instruments and (figures or pose.get("menu")))
        pair_ready=(split and phase=="race" and pose.get("second_camera") and (own_instruments or complete and self.overlay_raw is not None)
                    and not self.last_error and not self.jobs.error)
        native_phase=pair_ready if split else (phase=="race" or (self.diagnostic_native_attract and phase=="attract"))
        ready=bool(self.assets and self.assets["epoch"]==self.race_epoch and native_phase and pose.get("camera") and age<=.15
                   and (hidden or fresh_display(self.frame,self.overlay_metadata,now)))
        self.presenting,self.drawn=ready and not split,ready
        # The same for the menus. Films, the demonstration and pages that nobody
        # has decoded appear as they are, in a frame of their own.
        menu=None
        if self.input.own_instruments and (figures or pose.get("menu") or not split):
            if pose.get("status")=="race" and not attract:
                # The countdown hides that the HD view may still be on its way.
                # The app leaves this page as soon as it can show the race.
                menu=pose.get("menu") if phase=="race" and (ready or figures) else None
                clock=pose.get("real_clock",-1)
                if not menu and 0<=clock and clock+age<COUNTDOWN_SHOWN and not self.jobs.error:
                    menu=menu_state.loading(dict(track=pose.get("track_id")))
            elif phase in ("menu","loading","attract"):menu=pose.get("menu") or menu_state.picture()
        huds=pose.get("race_huds") if ready and own_instruments else None
        if huds and menu and menu.get("screen")=="pause":huds=race_hud.behind_pause(huds)
        assets=dict(self.assets) if ready else None
        if assets is not None:
            assets["world_scene"]=assets.get("world_scene",assets.get("scene"))
            assets["cars_scene"]=assets.get("cars_scene",assets.get("cars"))
        value={"schema":"screamer-live/v1","profile":"screamerrally-3dfx-v1","epoch":self.epoch,"sequence":self.seq,"seq":self.seq,
               "published_monotonic_ns":now,"sample_monotonic_ns":pose.get("sample_monotonic_ns",now),
               "timestamp_monotonic":pose.get("sample_monotonic_ns",now)/1e9,"physics_period_ms":30,
               "physics_period_source":"configured three100Hz timer ticks; observed clock changes measured separately",
               "status":phase,"mode":"race" if ready else "framebuffer","running":not self.stop,
               "bridge_pid":os.getpid(),"pose_age_ms":age*1000,"is_attract":attract,"is_split_screen":split,"race_flags":pose.get("flags"),
               "diagnostic_native_attract":self.diagnostic_native_attract,
               "race_state":pose.get("race_state"),"player_telemetry":pose.get("player_telemetry"),
               "race_hud":pose.get("race_hud") if ready and own_instruments else None,"menu":menu,
               "race_huds":huds,
               "original_hidden":bool(self.view and self.view.missing(now)),
               "camera_mode":pose.get("camera_mode"),"mirror_camera":pose.get("mirror_camera"),
               "second_camera":pose.get("second_camera") if split and ready else None,
               "animation_clock":pose.get("animation_clock", 0),
               "original_draw_distance":pose.get("original_draw_distance"),"camera":pose.get("camera"),"instances":pose.get("instances",[]),"hidden_instance_ids":pose.get("hidden_instance_ids",[]),
               "pose_sequence":self.pose_sequence,"assets_ready":ready,
               "assets":assets,"framebuffer":self.frame,"sky":pose.get("sky"),"cull_back_faces":True,
               "track_id":pose.get("track_id"),"scene_epoch":self.race_epoch,"guest_tick":pose.get("guest_tick"),
               "real_clock":pose.get("real_clock"),"simulation_clock":pose.get("simulation_clock"),
               "consistency":pose.get("consistency"),"acquisition_ms":pose.get("acquisition_ms"),
               "input":{"method":self.keyboard.method,"focused":self.input.focused,"held_keys":sorted(self.keyboard.held),"error":self.input_error or self.input.error},
               "metrics":{"elapsed_seconds":time.monotonic()-self.started,"http_requests":self.api.requests,
                          "received_bytes":self.api.received_bytes,"pose_attempts":self.feed.attempts if self.feed else 0,
                          "not_ready":self.feed.not_ready if self.feed else 0,"distinct_race_clock_states":self.feed.unique_clocks if self.feed else 0,
                          "observed_race_seconds":self.feed.active_race_ns/1e9 if self.feed else 0,
                          "observed_clock_transitions":self.feed.clock_transitions if self.feed else 0,
                          "observed_clock_transitions_hz":self.feed.clock_transitions/(self.feed.active_race_ns/1e9) if self.feed and self.feed.active_race_ns else 0},
               "renderer_notice":self.notice(ready,pose),
               "asset_error":self.jobs.error,"error":self.last_error}
        if menu and phase in ("menu","loading","attract"):
            # Menus are always of this moment, and the app wants time to go on
            # when a race with its slightly older pose follows.
            value.update(self.stage(menu,now),sample_monotonic_ns=now)
            self.menu_sample=now
        elif 0<self.menu_sample-value["sample_monotonic_ns"]<100_000_000:value["sample_monotonic_ns"]=self.menu_sample
        if self.input.language=="de":
            value.update(menu=menu and german.page(menu),renderer_notice=german.notice(value["renderer_notice"]))
        # These flags only allow the renderer to leave its last presentation
        # untouched. Never renew the timestamp, assets or HUD of a stale pose.
        waiting_for_race=(not ready and pose.get("status")=="race" and self.api.frame_sync
                and not (attract or split or self.stop or self.last_error or self.jobs.error)
                and pose.get("camera") and self.assets and self.assets["epoch"]==self.race_epoch)
        if waiting_for_race and phase=="paused":
            value["race_pose_expired"]=True
        if waiting_for_race and (hidden or complete):
            if phase=="paused" and self.wait_missed and (hidden or fresh_display(self.frame,self.overlay_metadata,now)):
                value["camera_wait_missed"]=True
            elif phase=="race" and self.frame and 0<=age<=.15:
                # On recovery the new pose may arrive one poll ahead of the
                # matching display. Only acknowledge an expired coherent pair.
                stamp=self.frame.get("capture_ns")
                if (type(stamp) is int and now-stamp>DISPLAY_MAX_AGE_NS
                        and fresh_display(self.frame,self.overlay_metadata,stamp)):
                    value["display_wait_missed"]=True
        if ready:
            value["scene_dir"]=str(Path(self.assets["scene"]).parent);value["cars_dir"]=str(Path(self.assets["cars"]).parent)
        label=bool(pose.get("race_hud") and pose["race_hud"]["replay"] and not pose["race_hud"]["camera"])
        if ready and own_instruments and (hidden or complete) and not label:
            value["hud"]=own_hud(not split and pose.get("mirror_enabled",False),pose.get("camera_mode"))
        elif ready and self.overlay_raw is not None and self.overlay_metadata is not None:
            value["hud"]=self.hud_publisher.publish(self.overlay_raw,self.overlay_metadata,
                mirror_enabled=not split and pose.get("mirror_enabled",False),
                camera_mode=pose.get("camera_mode"),edge_anchors=not split,instruments=not own_instruments,
                replay=own_instruments and label)
        return value

    def input_loop(self):
        try:
            while not self.stop:
                try:
                    self.keyboard.send(self.input.desired())
                    self.input_error=None
                except (OSError,ValueError,KeyError,TypeError) as error:
                    self.input_error=str(error)
                self.pressed.wait(.01);self.pressed.clear()
        finally:
            try:self.keyboard.release()
            except (OSError,ValueError):pass

    def retain_pose(self,pose):
        """A heartbeat cannot retimestamp the same completed simulation state."""
        old=self.last_pose or {}
        keys=("frame_clock_bits","status","flags","scene_key","camera_owner","cache_generation",
              "menu","camera_mode","mirror_enabled","hidden_instance_ids","mirror_camera",
              "second_owner","second_camera")
        changed=(any(pose.get(key)!=old.get(key) for key in keys)
                 or bool(pose.get("camera"))!=bool(old.get("camera")))
        at=pose["sample_monotonic_ns"]
        if changed:
            self.last_pose=pose;self.pose_sequence+=1;self.moved=at
        elif at-self.moved>STILL_AFTER_NS and self.input.own_instruments and (pose.get("menu") or {}).get("screen") in race_result.PAGES:
            # Behind the results of a replay the race stands still, although the
            # original goes on drawing it. As in a pause, this is its current state.
            self.last_pose=dict(old,sample_monotonic_ns=at)
        return changed

    def note_scene(self,pose,attract):
        """Keep one asset epoch pending until a capture worker has actually started."""
        generation=pose["cache_generation"]
        owner=pose["camera_owner"]
        if pose.get("second_owner"):owner=(owner,pose["second_owner"])
        changed=(pose["scene_key"]!=self.scene_key or self.previous_phase=="menu"
                 or (self.previous_attract and not attract)
                 or generation!=self.scene_cache_generation or owner!=self.scene_owner)
        if changed:
            self.scene_key=pose["scene_key"];self.scene_owner=owner
            self.scene_cache_generation=generation
            self.race_epoch=uuid.uuid4().hex;self.assets=None;self.capture_pending=True;self.capture_tries=0
        current=self.jobs.current
        if not current or current["epoch"]!=self.race_epoch:
            self.capture_pending=True
        return changed

    def handle_pose(self,pose,now):
        self.finished=pose["sample_monotonic_ns"]
        self.note_page(pose)
        attract=bool(pose.get("flags",0)&0x80)
        split=bool(pose.get("flags",0)&SPLIT_SCREEN)
        paired=split and bool(pose.get("second_owner")) and not attract
        if (self.last_pose or {}).get("second_owner")!=pose.get("second_owner"):
            self.overlay_raw=self.overlay_metadata=None
            self.feed.duel.restart()
        if split and not paired:
            # Unsupported layouts always use the original combined image.
            self.scene_key=self.race_epoch=self.assets=None
            self.capture_pending=False
            self.overlay_raw=self.overlay_metadata=None
        eligible=pose["status"]=="race" and (not split or paired) and (not attract or self.diagnostic_native_attract)
        if eligible:self.note_scene(pose,attract)
        # Consume the phase transition while keeping pending capture state.
        # A transient NotReady below must not create a fresh UUID on each retry.
        self.previous_phase=pose["status"];self.previous_attract=attract
        if eligible:
            if self.capture_pending and now-self.last_capture_try>(.25 if self.capture_tries<CAPTURE_TRIES else 4.):
                self.last_capture_try=now;self.capture_tries+=1
                # The race may still be loading, or be of a kind without an HD
                # view. The pose is good either way.
                try:memory=self.feed.capture_race(pose)
                except NotReady:pass
                else:
                    self.jobs.start(self.race_epoch,memory.data,memory.metadata)
                    self.capture_pending=False
            self.assets=self.jobs.poll(self.race_epoch)
        self.retain_pose(pose)

    def publish(self,now):
        """Everything new at once, and otherwise a sign of life now and then."""
        pose=self.last_pose or {}
        what=(self.pose_sequence,pose.get("status"),pose.get("sample_monotonic_ns"),self.last_error,self.race_epoch,bool(self.assets),
              self.last_frame_seq,bool(self.view and self.view.hidden))
        if what==self.published_as and now-self.published<HEARTBEAT:return
        self.published,self.published_as=now,what
        self.seq+=1;state=self.state()
        data=(json.dumps(state,separators=(",",":"),allow_nan=False)+"\n").encode()
        if self.channel and self.channel.send(data):
            # The file stays for whoever looks at a session from outside.
            if now-self.filed>=FILE_EVERY:self.filed=now;self.shelf.put(data)
            return
        atomic_bytes(self.args.state,data)

    def run(self):
        atomic_json(self.args.state,self.state())
        if not self.diagnostic_native_attract:
            self.input_thread=threading.Thread(target=self.input_loop,name="rally-input",daemon=True)
            self.input_thread.start()
        due=time.monotonic()
        try:
            while not self.stop:
                now=time.monotonic()
                if self.args.seconds and now-self.started>=self.args.seconds:break
                if self.args.parent_pid:
                    try:os.kill(self.args.parent_pid,0)
                    except ProcessLookupError:break
                self.last_error=None
                self.wait_missed=False
                self.poll_frame(now)
                try:
                    self.load_layout(now)
                    if self.feed:
                        pose=self.read_pose()
                        self.handle_pose(pose,now)
                        self.tidy_menus()
                except NotReady:
                    if self.feed and self.feed.cache_generation!=self.scene_cache_generation:
                        self.assets=None
                    try:
                        if self.feed:self.note_idle()
                    except (NotReady,OSError,ValueError,KeyError,TypeError):
                        pass        # only a nicer picture was at stake
                except (OSError,ValueError,KeyError,TypeError) as error:
                    self.last_error=str(error)
                self.note_error(now)
                if (self.last_pose or {}).get("status")=="race":self.refresh_after_wait()
                self.publish(now)
                self.direct_view(now)
                due+=1/self.args.poll_hz
                delay=due-time.monotonic()
                if delay>0:time.sleep(min(delay,.05))
                elif delay<-.2:due=time.monotonic()
        finally:
            self.stop=True;self.pressed.set()
            if self.input_thread:self.input_thread.join(timeout=1)
            if self.channel:self.channel.close()
            if self.shelf:self.shelf.close()
            self.jobs.stop();self.show.stop();self.seq+=1
            atomic_json(self.args.state,self.state())


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base-url",required=True)
    parser.add_argument("--layout",type=Path,required=True)
    parser.add_argument("--state",type=Path,required=True)
    parser.add_argument("--input",type=Path,required=True)
    parser.add_argument("--cache-root",type=Path,required=True)
    parser.add_argument("--extractor-dir",type=Path,required=True)
    parser.add_argument("--game-root",type=Path,help="Owned original Rally SR directory for exact sky assets")
    parser.add_argument("--parent-pid",type=int)
    parser.add_argument("--seconds",type=float,default=0)
    parser.add_argument("--poll-hz",type=float,default=100)
    parser.add_argument("--frame-hz",type=float,default=30)
    parser.add_argument("--allow-isr-input",action="store_true")
    parser.add_argument("--hud-profile",type=Path)
    parser.add_argument("--channel",help="A socket of the app. Without one, both sides use the files alone")
    parser.add_argument("--hd-split",action="store_true",help="Enable paired Rally cameras with HD scenery")
    parser.add_argument("--diagnostic-native-attract",action="store_true",
                        help="Read-only benchmark only: allow native assets in automatic attract scenes; disables input; not a shipping default")
    args=parser.parse_args()
    if not 1<=args.poll_hz<=120 or not 1<=args.frame_hz<=60 or not 0<=args.seconds<=86400:
        parser.error("Invalid bounded rate/duration")
    if args.parent_pid is not None and args.parent_pid<=1:parser.error("ParentPID must exceed1")
    session=Session(args)
    def stop(signum,frame):session.stop=True
    signal.signal(signal.SIGTERM,stop);signal.signal(signal.SIGINT,stop)
    session.run()


if __name__=="__main__":main()
