#!/usr/bin/env python3
"""Repeat a fixed input scenario in an isolated HOME under the mandatory timeout."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import resource
import shutil
import subprocess
import time

ROOT = Path(__file__).resolve().parents[1]


def safe_tree(directory):
    if any(part.startswith('backup-') or part == 'city-save-snapshot' for part in directory.parts):
        raise ValueError('Protected directory')
    for base, directories, files in os.walk(directory, followlinks=False):
        for name in directories + files:
            path = Path(base) / name
            if path.is_symlink() or name.startswith('backup-') or name == 'city-save-snapshot':
                raise ValueError(f'Protected/symlink entry: {path}')


def hashes(directory):
    safe_tree(directory)
    return {str(path.relative_to(directory)): hashlib.sha256(path.read_bytes()).hexdigest()
            for path in sorted(directory.rglob('*')) if path.is_file() and path.name != 'display.bin'}


def analyze(path, start, end):
    frames = [json.loads(line) for line in path.read_text().splitlines()]
    frames = [frame for frame in frames if frame.get('type') == 'frame' and start <= frame['elapsed_s'] <= end]
    if not frames:
        return {'frames': 0}
    values = sorted(frame['ms'] for frame in frames)
    quantile = lambda fraction: values[math.ceil(fraction * len(values)) - 1]
    return dict(frames=len(frames), avg_ms=sum(values) / len(values), p50_ms=quantile(.5),
                p95_ms=quantile(.95), p99_ms=quantile(.99), max_ms=values[-1],
                stages_ms={stage: sum(frame['stages_ms'][stage] for frame in frames) / len(frames)
                           for stage in frames[0]['stages_ms']},
                counts={counter: sum(frame['counts'][counter] for frame in frames)
                        for counter in frames[0]['counts']},
                per_frame={counter: sum(frame['counts'][counter] for frame in frames) / len(frames)
                           for counter in frames[0]['counts']})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--save-source', type=Path, default=Path.home() / '.local/share/usm/hdd')
    parser.add_argument('--scenario', type=Path, default=ROOT / 'tests/perf_city_scenario.json')
    parser.add_argument('--warm-from', type=Path)
    parser.add_argument('--profile-off', action='store_true')
    parser.add_argument('--validation', action='store_true')
    parser.add_argument('--input-trace', action='store_true')
    parser.add_argument('--start', type=float, default=49.5)
    parser.add_argument('--end', type=float, default=52.9)
    args = parser.parse_args()
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    home = out / 'home'
    data = home / '.local/share/usm'
    (data / 'assets').mkdir(parents=True)
    (data / 'assets/game.iso').symlink_to((ROOT / 'Ultimate-Spider-Man-full.iso').resolve(strict=True))
    source = args.save_source.resolve(strict=True)
    original_before = hashes(source)
    shutil.copytree(source, data / 'hdd')
    before = hashes(data / 'hdd')
    (data / 'usm.toml').write_text('[keys]\npause = "F12"\n')
    scenario = json.loads(args.scenario.read_text())
    (out / 'scenario.json').write_text(json.dumps(scenario, indent=2))
    if args.warm_from:
        for name in ('shadercache',):
            cache = args.warm_from.resolve() / 'home/.local/share/usm' / name
            if cache.is_dir():
                safe_tree(cache)
                shutil.copytree(cache, data / name)
    env = dict(os.environ, HOME=str(home), SDL_VIDEO_DRIVER='x11', SDL_VIDEODRIVER='x11',
               SDL_AUDIODRIVER='dummy', SDL_VIDEO_X11_XINPUT2='0', USM_FRAME_DUMP='0',
               USM_SAVE_TRACE='0', USM_CAPTURE_ENABLE='1', MESA_SHADER_CACHE_DISABLE='true',
               USM_PERF_PROFILE='0' if args.profile_off else '1', USM_PERF_OUTPUT=str(out / 'frames.jsonl'))
    for name in ('USM_UNLOCK_CITY_TEST', 'USM_CAPTURE_FRAME', 'USM_CAPTURE_DIR', 'VK_INSTANCE_LAYERS',
                 'VK_LOADER_DEBUG', 'USM_CHEAT_TRACE', 'USM_FORCE_SOFTWARE_BC'):
        env.pop(name, None)
    if args.validation:
        env.update(VK_INSTANCE_LAYERS='VK_LAYER_KHRONOS_validation', VK_LOADER_DEBUG='error,warn,layer')
    if args.input_trace:
        env['USM_CHEAT_TRACE'] = '1'
    binary = ROOT / 'build/usm_linux'
    (out / 'binary.sha256').write_text(hashlib.sha256(binary.read_bytes()).hexdigest() + '\n')
    (out / 'save-before.json').write_text(json.dumps(original_before, indent=2))
    events = []
    held = set()

    def command(*words):
        return subprocess.run(words, cwd=ROOT, env=env, capture_output=True, text=True, check=True).stdout.strip()

    with (out / 'runtime.log').open('w') as log:
        began = time.monotonic()
        game = subprocess.Popen(['timeout', '--signal=INT', '--kill-after=3s', '55s', str(binary)],
                                cwd=ROOT, env=env, stdout=log, stderr=log)
        window = None
        try:
            for _ in range(120):
                time.sleep(.1)
                if game.poll() is not None:
                    raise RuntimeError('Game exited before creating its window')
                children = Path(f'/proc/{game.pid}/task/{game.pid}/children').read_text().split()
                if len(children) != 1:
                    continue
                result = subprocess.run(['xdotool', 'search', '--onlyvisible', '--pid', children[0]],
                                        env=env, capture_output=True, text=True)
                windows = result.stdout.splitlines()
                if len(windows) == 1:
                    window = windows[0]
                    break
            if not window:
                raise RuntimeError('No unique PID-owned game window')
            command('xdotool', 'windowfocus', window)
            subprocess.run(['xdotool', 'windowactivate', '--sync', window], env=env,
                           capture_output=True, timeout=3, check=True)

            def inject(action, value):
                command('xdotool', 'windowactivate', '--sync', window)
                focus = command('xdotool', 'getwindowfocus')
                if command('xdotool', 'getwindowpid', focus) != children[0]:
                    raise RuntimeError('Keyboard focus does not belong to the game PID')
                command('xdotool', action, '--clearmodifiers', value)

            for deadline, action, value in scenario:
                time.sleep(max(0, began + deadline - time.monotonic()))
                if game.poll() is not None:
                    raise RuntimeError('Game exited during scenario')
                if action == 'capture':
                    directory = data / 'captures'
                    directory.mkdir(exist_ok=True)
                    previous = set(directory.glob('*.ppm'))
                    (directory / 'capture.flag').touch()
                    for _ in range(35):
                        time.sleep(.1)
                        fresh = set(directory.glob('*.ppm')) - previous
                        if fresh:
                            from PIL import Image
                            try:
                                Image.open(next(iter(fresh))).save(out / f'{value}.png')
                                break
                            except OSError:
                                pass
                    else:
                        raise RuntimeError(f'Missing screenshot: {value}')
                elif action in ('key', 'keydown', 'keyup'):
                    if action == 'key':
                        inject('keydown', value)
                        time.sleep(.65)
                        inject('keyup', value)
                    else:
                        inject(action, value)
                    if action == 'keydown':
                        held.add(value)
                    elif action == 'keyup':
                        held.discard(value)
                else:
                    raise ValueError(action)
                events.append(dict(scheduled_s=deadline, actual_s=time.monotonic() - began,
                                   action=action, value=value))
                (out / 'events.json').write_text(json.dumps(events, indent=2))
            status = game.wait()
        finally:
            if window and game.poll() is None:
                for key in held:
                    subprocess.run(['xdotool', 'keyup', key], env=env, capture_output=True)
            if game.poll() is None:
                game.wait()
    original_after = hashes(source)
    after = hashes(data / 'hdd')
    (out / 'save-after.json').write_text(json.dumps(original_after, indent=2))
    text = (out / 'runtime.log').read_text(errors='replace')
    result = dict(timeout_exit=status, original_saves_unchanged=original_before == original_after,
                  copied_saves_unchanged=before == after, original_save_files=len(original_before),
                  validation_requested=args.validation,
                  validation_loaded='Insert instance layer "VK_LAYER_KHRONOS_validation"' in text,
                  validation_errors=len(re.findall(r'Validation Error', text)),
                  vk_errors=len(re.findall(r'VK_ERROR', text)),
                  draw_fail_nonzero=re.findall(r'draw_fail=[1-9][0-9]*', text),
                  draw_fail_reported=bool(re.search(r'draw_fail=', text)),
                  graceful_exit='Exit (0)' in text,
                  scope='Fixed input sequence; scene confirmation requires screenshots')
    if not args.profile_off and (out / 'frames.jsonl').exists():
        result['full'] = analyze(out / 'frames.jsonl', 0, 55)
        result['window'] = analyze(out / 'frames.jsonl', args.start, args.end)
    (out / 'result.json').write_text(json.dumps(result, indent=2))
    print(json.dumps(result, indent=2), flush=True)
    assert original_before == original_after, 'Original saves changed'
    assert status == 124, f'Unexpected game/timeout exit: {status}'
    assert result['validation_errors'] == 0 and result['vk_errors'] == 0


if __name__ == '__main__':
    main()
