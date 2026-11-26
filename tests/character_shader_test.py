#!/usr/bin/env python3
"""Compile the actual character HLSL injected by the Vulkan backend."""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
source = (root / 'native/vulkan.cpp').read_text()
start = source.index('    // 3D Character Cel-Shading')
end = source.index('    )";', start)
body = source[start:end]
shader = '''Texture2D<float4> tex0 : register(t0);
SamplerState smp0 : register(s0);
struct PSIn { float4 pos : SV_Position; float4 tc0 : TEXCOORD0;
float4 tc3 : TEXCOORD3; float4 d0 : COLOR0; };
float4 main(PSIn i) : SV_Target0 { float4 outc = i.d0;
''' + body + '\nreturn outc; }\n'
with tempfile.TemporaryDirectory(dir=os.environ['TMPDIR'], prefix='r41-shader-') as folder:
    path = Path(folder) / 'character.frag.hlsl'
    path.write_text(shader)
    subprocess.run(['glslangValidator', '-D', '-V', '-S', 'frag', '-e', 'main',
                    str(path), '-o', str(Path(folder) / 'character.spv')], check=True)
print('character HLSL: PASS')
