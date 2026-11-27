#!/usr/bin/env python3
"""Strict standalone performance tests plus the mandatory save/render regressions."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--tsan', action='store_true')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='usm-perf-tests-') as directory:
        out = Path(directory)
        base = [os.environ.get('CXX', 'c++'), '-std=c++20', '-Wall', '-Wextra', '-Werror',
                '-ffunction-sections', '-fdata-sections', '-Inative', '-Isdk/runtime', '-Isrc']
        base += ['-fsanitize=thread', '-O1', '-g'] if args.tsan else ['-O2']
        end = ['-Wl,--gc-sections', '-pthread']

        def run(*words, env=None):
            print('+', ' '.join(map(str, words)), flush=True)
            subprocess.run(list(map(str, words)), cwd=ROOT, env=env, check=True)

        run(*base, '-DUSM_ENABLE_PERF_PROFILE=1', 'tests/perf_profile_test.cpp',
            'native/perf_profile.cpp', *end, '-o', out / 'profile')
        profile = out / 'frames.jsonl'
        env = dict(os.environ, USM_PERF_PROFILE='1', USM_PERF_OUTPUT=str(profile))
        run(out / 'profile', env=env)
        records = [json.loads(line) for line in profile.read_text().splitlines()]
        frames = [record for record in records if record['type'] == 'frame']
        assert len(frames) == 1
        assert frames[0]['counts']['upload_bytes'] == 64000
        assert frames[0]['counts']['draw'] == 1
        assert frames[0]['counts']['texture_upload'] == 1
        assert frames[0]['stages_ms']['draw_record'] > 0
        assert frames[0]['stages_ms']['texture_upload'] > 0
        assert frames[0]['stages_ms']['vertex_copy'] > 0
        assert frames[0]['stages_ms']['draw_dispatch'] > 0
        disabled = out / 'disabled.jsonl'
        run(out / 'profile', 'disabled', env=dict(env, USM_PERF_PROFILE='0', USM_PERF_OUTPUT=str(disabled)))
        assert not disabled.exists()
        run(*base, 'tests/perf_profile_test.cpp', 'native/perf_profile.cpp', *end, '-o', out / 'off')
        run(out / 'off', env=env)
        symbols = subprocess.check_output(['nm', '-C', str(out / 'off')], text=True)
        assert 'perf::' not in symbols
        run(*base, 'tests/vertex_upload_test.cpp', *end, '-o', out / 'vertex_upload')
        run(out / 'vertex_upload')
        run(*base, 'tests/draw_command_cache_test.cpp', *end, '-o', out / 'draw_command_cache')
        run(out / 'draw_command_cache')
        run(*base, 'tests/savegame_test.cpp', 'sdk/runtime/kernel/crypto.cpp', *end, '-o', out / 'savegame')
        for mode in ('mapping', 'capacity', 'flush', 'signature', 'overlapped', 'cycle'):
            run(out / 'savegame', mode, env=dict(os.environ, TMPDIR=str(out)))
        for name in ('hud_projection', 'ui_layering', 'skinning', 'render_state', 'r45_shader'):
            sources = [f'tests/{name}_test.cpp']
            if name == 'r45_shader':
                sources.append('sdk/runtime/gpu/shaders.cpp')
            run(*base, *sources, *end, '-o', out / name)
            run(out / name)
    print('Performance + save/render regressions' + (' + ThreadSanitizer' if args.tsan else '') + ': PASS')


if __name__ == '__main__':
    main()
