#!/usr/bin/env python3
"""Strict session-state and actual USM config-registration regressions."""
import argparse
import os
from pathlib import Path
import tempfile
from run_camera_tests import dependency, run


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--tsan', action='store_true')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='usm-cheats-') as directory:
        out = Path(directory)
        base = [os.environ.get('CXX', 'c++'), '-std=c++20', '-Wall', '-Wextra', '-Werror',
                '-ffunction-sections', '-fdata-sections', '-Isrc', '-Inative/compat', '-Isdk/runtime',
                '-isystem', str(dependency('tomlplusplus-src') / 'include')]
        if args.tsan:
            base += ['-fsanitize=thread', '-O1', '-g']
        end = ['-Wl,--gc-sections', '-pthread']
        run(*base, 'tests/cheat_state_test.cpp', *end, '-o', out / 'state')
        run(out / 'state')
        run(*base, 'tests/cheat_config_test.cpp', 'src/common/game_info.cpp', *end, '-o', out / 'config')
        run(out / 'config')
        run(*base, '-Igenerated/game', 'tests/cheat_hooks_test.cpp', 'src/game/cheats.cpp',
            *end, '-o', out / 'hooks')
        run(out / 'hooks')
        run(*base, '-Inative', '-Ithird_party/SDL/include',
            '-isystem', str(dependency('imgui-src')),
            'tests/cheat_menu_test.cpp', 'src/common/menu.cpp', *end, '-o', out / 'menu')
        run(out / 'menu')
    print('Cheat tests' + (' + ThreadSanitizer' if args.tsan else '') + ': PASS', flush=True)


if __name__ == '__main__':
    main()
