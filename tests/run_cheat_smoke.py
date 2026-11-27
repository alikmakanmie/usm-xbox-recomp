#!/usr/bin/env python3
"""Linux Vulkan/cheats-panel smoke test, NOT proof of gameplay cheat effects.

Requires a working X11 Vulkan display, xdotool, nm and Pillow. All input is sent
only to the launched game's PID-owned window. No X server or HTTP server starts.
The game always runs under the mandated 55-second timeout in a new isolated HOME.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import resource
import shutil
import struct
import subprocess
import tempfile
import time
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
LEGACY_CONFIG = '''god_mode = true
unlock_levels = true
game_speed = 150
rapid_fire = 4
aimbot = true
costume_override = true
render_percent = 67
right_stick_sensitivity = 1.0
'''


def hashes(directory):
    # kernel::Boot consumes/removes display.bin; it is not a game save slot.
    return {str(path.relative_to(directory)): hashlib.sha256(path.read_bytes()).hexdigest()
            for path in sorted(directory.rglob('*')) if path.is_file() and path.name != 'display.bin'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--save-source', type=Path, help='Optional HDD tree to COPY into the isolated HOME')
    parser.add_argument('--image', type=Path, default=ROOT / 'Ultimate-Spider-Man-full.iso')
    args = parser.parse_args()
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    binary = (ROOT / 'build/usm_linux').resolve()
    home = Path(tempfile.mkdtemp(prefix='usm-cheats-smoke-'))
    data = home / '.local/share/usm'
    (data / 'assets').mkdir(parents=True)
    (data / 'assets/game.iso').symlink_to(args.image.resolve(strict=True))
    if args.save_source:
        source = args.save_source.resolve(strict=True)
        if any(part.startswith('backup-') or part == 'city-save-snapshot' for part in source.parts):
            raise ValueError('Protected source directory')
        # Refuse nested protected trees and symlinks before following/copying anything.
        for path in source.rglob('*'):
            if path.is_symlink() or path.name.startswith('backup-') or path.name == 'city-save-snapshot':
                raise ValueError(f'Unsafe save source entry: {path}')
        shutil.copytree(source, data / 'hdd')
    else:
        (data / 'hdd').mkdir()
    config = data / 'usm.toml'
    config.write_text(LEGACY_CONFIG)
    before = hashes(data / 'hdd')
    (out / 'save-before.json').write_text(json.dumps(before, indent=2))
    env = dict(os.environ, HOME=str(home), SDL_VIDEO_DRIVER='x11', SDL_VIDEODRIVER='x11',
               SDL_AUDIODRIVER='dummy', SDL_VIDEO_X11_XINPUT2='0',
               VK_INSTANCE_LAYERS='VK_LAYER_KHRONOS_validation', VK_LOADER_DEBUG='error,warn,layer',
               USM_SAVE_TRACE='0', USM_FRAME_DUMP='0', USM_CAPTURE_ENABLE='1')
    for name in ('USM_UNLOCK_CITY_TEST', 'USM_CAPTURE_FRAME', 'USM_CAPTURE_DIR'):
        env.pop(name, None)

    def command(*words):
        result = subprocess.run(words, env=env, capture_output=True, text=True, check=True)
        return result.stdout.strip()

    # Host ELF symbol, not a guessed guest/save offset. Only four host state bytes are read.
    symbols = command('nm', '-C', str(binary)).splitlines()
    matches = [line for line in symbols if line.endswith(' cheats::detail::session')]
    if len(matches) != 1:
        raise RuntimeError('Expected one host cheat-state symbol in the unstripped Linux binary')
    symbol_offset = int(matches[0].split()[0], 16)
    snapshots = []
    with (out / 'runtime.log').open('w') as log:
        game = subprocess.Popen(['timeout', '--signal=INT', '--kill-after=3s', '55s', str(binary)],
                                cwd=ROOT, env=env, stdout=log, stderr=log)
        try:
            time.sleep(6)
            children = Path(f'/proc/{game.pid}/task/{game.pid}/children').read_text().split()
            if len(children) != 1:
                raise RuntimeError(f'Expected one timeout child, got {children}')
            pid = children[0]
            windows = command('xdotool', 'search', '--onlyvisible', '--pid', pid).splitlines()
            if len(windows) != 1:
                raise RuntimeError(f'Expected one game-owned X11 window, got {windows}')
            window = windows[0]
            mappings = Path(f'/proc/{pid}/maps').read_text().splitlines()
            mapping = next(line for line in mappings
                           if line.endswith(str(binary)) and line.split()[2] == '00000000')
            address = int(mapping.split('-')[0], 16) + symbol_offset

            def state(label):
                with Path(f'/proc/{pid}/mem').open('rb', buffering=0) as memory:
                    memory.seek(address)
                    word, = struct.unpack('<I', memory.read(4))
                snapshot = dict(label=label, god_mode=bool(word & 1), unlock_levels=bool(word & 2),
                                costume_override=bool(word & 4), costume_index=(word >> 3) & 7,
                                game_speed=(word >> 6) & 255)
                snapshots.append(snapshot)
                assert word == 100 << 6, snapshot

            def key(name):
                command('xdotool', 'key', '--window', window, '--clearmodifiers', '--delay', '180', name)
                time.sleep(.4)

            def capture(label):
                directory = data / 'captures'
                directory.mkdir(exist_ok=True)
                previous = set(directory.glob('*.ppm'))
                (directory / 'capture.flag').touch()
                for _ in range(40):
                    time.sleep(.1)
                    fresh = set(directory.glob('*.ppm')) - previous
                    if fresh:
                        try:
                            Image.open(next(iter(fresh))).save(out / f'{label}.png')
                            return
                        except OSError:
                            pass
                raise RuntimeError(f'Framebuffer capture missing: {label}')

            state('cold launch with hostile legacy config')
            key('F10')
            capture('graphics')
            for _ in range(3):
                key('Tab')
            key('Return')
            capture('cheats')
            key('Tab')
            key('space')
            state('Disable All Cheats')
            capture('disable-all')
            key('Tab')
            key('Tab')
            key('space')
            state('Cheats category reset')
            capture('category-reset')
            assert config.read_text() == LEGACY_CONFIG, 'Cheat resets unexpectedly saved settings'
            status = game.wait()
        finally:
            if game.poll() is None:
                game.wait()  # timeout still enforces 55s + 3s; never leave an orphan.
    after = hashes(data / 'hdd')
    (out / 'save-after.json').write_text(json.dumps(after, indent=2))
    text = (out / 'runtime.log').read_text()
    errors = re.findall(r'Validation Error|VUID-[^\s]+|VK_ERROR[^\s]*', text)
    result = dict(home=str(home), timeout_exit=status, state_snapshots=snapshots,
                  save_file_count=len(before), save_hashes_identical=before == after,
                  validation_instance='Insert instance layer "VK_LAYER_KHRONOS_validation"' in text,
                  validation_device='Inserted device layer "VK_LAYER_KHRONOS_validation"' in text,
                  validation_or_vk_errors=errors, runtime_verified_active_cheats=[],
                  scope='Cold launch and settings panel only; no gameplay cheat is verified.')
    (out / 'acceptance.json').write_text(json.dumps(result, indent=2))
    print(json.dumps(result, indent=2), flush=True)
    assert status == 124 and 'Exit (0)' in text
    assert before == after and not errors
    assert result['validation_instance'] and result['validation_device']


if __name__ == '__main__':
    main()
