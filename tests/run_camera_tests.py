#!/usr/bin/env python3
"""Run native/Java camera regressions against the production input code."""
import argparse
import os
from pathlib import Path
import resource
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))


def run(*args):
    print('+', ' '.join(map(str, args)), flush=True)
    subprocess.run(list(map(str, args)), cwd=ROOT, check=True)


def dependency(name):
    for base in (ROOT / 'build-linux/_deps', *sorted((ROOT / 'app/.cxx').glob('*/*/*/_deps'))):
        candidate = base / name
        if candidate.is_dir():
            return candidate
    raise SystemExit(f'Missing cached dependency: {name}; configure the Android or Linux build first')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--tsan', action='store_true')
    args = parser.parse_args()
    scratch = os.environ.get('TMPDIR', str(ROOT / '.test-cache'))
    Path(scratch).mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='usm-camera-', dir=scratch) as temporary:
        out = Path(temporary)
        compiler = os.environ.get('CXX', 'c++')
        base = [compiler, '-std=c++20', '-O0', '-g0', '-ffunction-sections', '-fdata-sections',
                '-Wall', '-Wextra', '-Werror', '-Inative/compat', '-Isdk/harness/compat', '-Isdk/runtime', '-Isrc', '-Inative',
                '-Ithird_party/SDL/include', '-Igenerated/game']
        if args.tsan:
            base += ['-fsanitize=thread', '-O1', '-g']
        end = ['-Wl,--gc-sections', '-pthread']
        run(*base, '-isystem', str(dependency('imgui-src')),
            '-isystem', str(dependency('tomlplusplus-src') / 'include'),
            'tests/touch_camera_test.cpp', *end, '-o', out / 'touch')
        for scenario in ('look', 'button', 'merge', 'fixed-pointer', 'pointer', 'reset', 'sensitivity', 'panel', 'concurrent-settings', 'concurrent'):
            run(out / 'touch', scenario)
        run(*base, 'tests/input_camera_test.cpp', *end, '-o', out / 'input')
        run(out / 'input')
        run(*base, '-w', 'tests/xinput_camera_test.cpp', 'generated/game/x86_recomp.38.cpp',
            *end, '-o', out / 'xinput')
        run(out / 'xinput')
        java_home = Path(os.environ.get('JAVA_HOME', str(ROOT / 'jdk-21')))
        javac = java_home / 'bin/javac'
        java = java_home / 'bin/java'
        run(javac if javac.is_file() else shutil.which('javac'), '-d', out,
            'app/src/main/java/com/racas/usm/GamepadAxes.java', 'tests/GamepadAxesTest.java')
        run(java if java.is_file() else shutil.which('java'), '-cp', out, 'com.racas.usm.GamepadAxesTest')
    print('Camera regression suite' + (' + native ThreadSanitizer' if args.tsan else '') + ': PASS', flush=True)


if __name__ == '__main__':
    main()
