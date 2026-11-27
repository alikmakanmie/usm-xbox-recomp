#!/usr/bin/env python3
"""Isolated R46 SDL virtual-gamepad scenario, no keyboard injection."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import resource
import shutil
import subprocess
import time

from run_perf_profile import analyze

ROOT = Path(__file__).resolve().parents[1]


def hashes(directory):
    directory = Path(directory).absolute()
    if any(part.startswith('backup-') for part in directory.parts):
        raise ValueError(f'Protected directory: {directory}')
    for path in (directory, *directory.parents):
        if path.is_symlink():
            raise ValueError(f'Symlink ancestor: {path}')
    result = {}
    for base, directories, files in os.walk(directory, followlinks=False):
        for name in directories + files:
            path = Path(base) / name
            if name.startswith('backup-') or path.is_symlink():
                raise ValueError(f'Protected/symlink entry: {path}')
        for name in files:
            path = Path(base) / name
            result[str(path.relative_to(directory))] = hashlib.sha256(path.read_bytes()).hexdigest()
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--binary', type=Path, default=ROOT / 'build/usm_linux')
    parser.add_argument('--scenario', type=Path, default=ROOT / 'tests/perf_gamepad_city.json')
    parser.add_argument('--save-source', type=Path, default=Path('/home/alikmakanmie/workspace/usm-native/city-save-snapshot/hdd'))
    parser.add_argument('--warm-from', type=Path)
    parser.add_argument('--profile-off', action='store_true')
    parser.add_argument('--validation', action='store_true')
    args = parser.parse_args()
    if not Path(os.environ.get('XAUTHORITY', '/')).parent.name.startswith('xvfb-run.'):
        raise RuntimeError('Run under a private xvfb-run session')
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    home = output / 'home'
    data = home / '.local/share/usm'
    (data / 'assets').mkdir(parents=True)
    hashes(args.save_source)
    source = args.save_source.resolve(strict=True)
    original = hashes(source)
    active = Path.home() / '.local/share/usm/hdd'
    active_before = hashes(active)
    (output / 'save-before.json').write_text(json.dumps(dict(snapshot=original, active=active_before), indent=2))
    shutil.copytree(source, data / 'hdd')
    (data / 'assets/game.iso').symlink_to((ROOT / 'Ultimate-Spider-Man-full.iso').resolve(strict=True))
    if args.warm_from:
        if any(part.startswith('backup-') for part in args.warm_from.absolute().parts):
            raise ValueError('Protected warm-cache directory')
        cache = args.warm_from.resolve() / 'home/.local/share/usm/shadercache'
        hashes(cache)
        shutil.copytree(cache, data / 'shadercache')
    scenario = json.loads(args.scenario.read_text())
    (output / 'scenario.json').write_text(json.dumps(scenario, indent=2))
    state_file = output / 'gamepad.txt'
    state_file.write_text(''.join(' '.join(map(str, state)) + '\n' for state in scenario['states']))
    shim = ROOT / 'build/perf-gamepad.so'
    subprocess.run(['c++', '-std=c++20', '-Wall', '-Wextra', '-Werror', '-O2', '-shared', '-fPIC',
                    '-I' + str(ROOT / 'third_party/SDL/include'), str(ROOT / 'tests/perf_gamepad.cpp'),
                    '-L' + str(ROOT / 'build/SDL'), '-Wl,-rpath,' + str(ROOT / 'build/SDL'),
                    '-lSDL3', '-ldl', '-o', str(shim)], check=True)
    env = {key: value for key, value in os.environ.items() if not key.startswith('USM_')}
    env.update(HOME=str(home), XDG_DATA_HOME=str(home / '.local/share'),
               XDG_CONFIG_HOME=str(home / '.config'), XDG_CACHE_HOME=str(home / '.cache'),
               SDL_VIDEODRIVER='x11', SDL_AUDIODRIVER='dummy', MESA_VK_WSI_DEBUG='sw',
               MESA_SHADER_CACHE_DISABLE='true', USM_CAPTURE_ENABLE='1',
               USM_CAPTURE_DIR=str(output / 'captures'), USM_FRAME_DUMP='0',
               USM_PERF_PROFILE='0' if args.profile_off else '1',
               USM_PERF_OUTPUT=str(output / 'frames.jsonl'),
               LD_PRELOAD=str(shim), USM_GAMEPAD_SCENARIO=str(state_file),
               SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT='0x1209/0x0046',
               SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS='1')
    env.pop('VK_INSTANCE_LAYERS', None)
    env.pop('VK_LOADER_DEBUG', None)
    if args.validation:
        env.update(VK_INSTANCE_LAYERS='VK_LAYER_KHRONOS_validation', VK_LOADER_DEBUG='error,warn,layer')
    binary = args.binary.resolve(strict=True)
    (output / 'binary.sha256').write_text(hashlib.sha256(binary.read_bytes()).hexdigest() + '\n')
    error = None
    events = []
    with (output / 'runtime.log').open('w') as log:
        began = time.monotonic()
        env['USM_GAMEPAD_ORIGIN'] = str(began)
        game = subprocess.Popen(['timeout', '--signal=INT', '--kill-after=3s', '55s', str(binary)],
                                cwd=ROOT, env=env, stdout=log, stderr=log)
        try:
            for attempt in range(100):
                children = Path(f'/proc/{game.pid}/task/{game.pid}/children').read_text().split()
                if len(children) == 1:
                    found = subprocess.run(['xdotool', 'search', '--onlyvisible', '--pid', children[0]],
                                           env=env, capture_output=True, text=True, timeout=3)
                    windows = found.stdout.splitlines()
                    if len(windows) == 1:
                        subprocess.run(['xdotool', 'windowsize', windows[0], '1280', '720'],
                                       env=env, check=True, timeout=3)
                        subprocess.run(['xdotool', 'windowfocus', windows[0]],
                                       env=env, check=True, timeout=3)
                        break
                time.sleep(.05)
            else:
                raise RuntimeError('No unique PID-owned game window')
            for deadline in scenario['captures']:
                time.sleep(max(0, began + deadline - time.monotonic()))
                if game.poll() is not None:
                    raise RuntimeError('Game exited before capture')
                capture = output / 'captures'
                capture.mkdir(exist_ok=True)
                (capture / 'capture.flag').touch()
                events.append(dict(requested_s=deadline, actual_s=time.monotonic() - began))
        except Exception as exception:
            error = repr(exception)
        finally:
            status = game.wait()
    after = dict(snapshot=hashes(source), active=hashes(active))
    (output / 'save-after.json').write_text(json.dumps(after, indent=2))
    (output / 'captures.json').write_text(json.dumps(events, indent=2))
    from PIL import Image
    for path in (output / 'captures').glob('*.ppm'):
        with Image.open(path) as image:
            image.save(path.with_suffix('.png'))
    text = (output / 'runtime.log').read_text(errors='replace')
    result = dict(timeout_exit=status, scenario_error=error,
                  snapshot_unchanged=original == after['snapshot'], active_saves_unchanged=active_before == after['active'],
                  validation_requested=args.validation,
                  validation_loaded='Insert instance layer "VK_LAYER_KHRONOS_validation"' in text,
                  validation_errors=len(re.findall('Validation Error', text)),
                  validation_warnings=len(re.findall('Validation Warning', text)),
                  vk_errors=len(re.findall('VK_ERROR', text)),
                  gamepad_attached='[PERF-GAMEPAD] attached' in text,
                  scene='UNCONFIRMED: inspect internal framebuffer captures',
                  captures=[str(path.relative_to(output)) for path in sorted((output / 'captures').glob('*.png'))])
    if (output / 'frames.jsonl').is_file():
        result['window'] = analyze(output / 'frames.jsonl', *scenario['window'])
    (output / 'result.json').write_text(json.dumps(result, indent=2))
    print(json.dumps(result, indent=2), flush=True)
    assert result['snapshot_unchanged'] and result['active_saves_unchanged']
    assert status == 124 and error is None
    assert result['gamepad_attached']
    assert result['validation_errors'] == 0 and result['vk_errors'] == 0
    if args.validation:
        assert result['validation_loaded']


if __name__ == '__main__':
    main()
