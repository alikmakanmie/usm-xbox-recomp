#!/usr/bin/env python3
"""Strict settings/config regressions; --tsan also instruments production input paths."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile
from run_camera_tests import ROOT, dependency, run

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--tsan', action='store_true')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='usm-settings-', dir='/tmp') as d:
        out = Path(d)
        base = [os.environ.get('CXX', 'c++'), '-std=c++20', '-Wall', '-Wextra', '-Werror',
                '-ffunction-sections', '-fdata-sections', '-Inative/compat', '-Isdk/harness/compat',
                '-Isdk/runtime', '-Isrc', '-Inative', '-Ithird_party/SDL/include',
                '-isystem', str(dependency('imgui-src')),
                '-isystem', str(dependency('tomlplusplus-src') / 'include')]
        if args.tsan:
            base += ['-fsanitize=thread', '-O1', '-g']
        end = ['-Wl,--gc-sections', '-pthread']
        run(*base, 'tests/settings_test.cpp', *end, '-o', out / 'settings')
        run(out / 'settings')
        run(*base, 'tests/touch_camera_test.cpp', *end, '-o', out / 'touch')
        for scenario in ('look', 'button', 'merge', 'fixed-pointer', 'pointer', 'reset',
                         'sensitivity', 'panel', 'concurrent-settings', 'concurrent'):
            run(out / 'touch', scenario)
        run(*base, 'tests/input_camera_test.cpp', *end, '-o', out / 'input')
        run(out / 'input')
    print('Settings tests' + (' + ThreadSanitizer' if args.tsan else '') + ': PASS')

if __name__ == '__main__':
    main()
