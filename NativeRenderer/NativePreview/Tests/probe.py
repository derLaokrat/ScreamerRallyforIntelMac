"""Look for the cause of a GPU error: one thing after another."""
import os, sys, json, subprocess
from pathlib import Path
import check_live_rendering as live
out = Path(sys.argv[1]).resolve()
binary = live.build(out / 'strict')
plans = [('control', {'PROBE_NO_WARMUP': '1'}, ['--scene-scale', '1'], 2), ('small', {'PROBE_NO_WARMUP': '1'}, ['--scene-scale', '.7'], 3),
         ('changing', {'PROBE_NO_WARMUP': '1', 'PROBE_TOGGLE': '1'}, [], 3), ('warm', {}, ['--scene-scale', '1'], 3), ('everything', {}, [], 3)]
for n in range(max(p[3] for p in plans)):
    for name, env, options, times in plans:
        if n >= times: continue
        for key in ('PROBE_NO_WARMUP', 'PROBE_TOGGLE'): os.environ.pop(key, None)
        os.environ.update(env)
        case = f'{name}-{n}'
        live.CASES[case] = (0, 'race', 15, ['--hd-tracks', '--conditions', 'night', *options])
        folder = out / case
        try: result = live.run(binary, case, out, False)
        except Exception as error: result = repr(error)
        report = json.loads((folder / 'report.json').read_text()) if (folder / 'report.json').exists() else {}
        print('##', case, {k: report.get(k) for k in ('native_world_frames', 'original_fallback_frames', 'gpu_errors', 'gpu_mean_ms', 'gpu_p95_ms', 'hd_scene_load_ms', 'last_gpu_error', 'cpu_encode_p95_ms')}, (report.get('scene_scale') or {}), flush=True)
        for line in (folder / 'renderer.log').read_text(errors='replace').splitlines():
            if 'PROBE' in line: print('   ', line)
