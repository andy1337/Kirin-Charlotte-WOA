#!/usr/bin/env python3
"""Compile actual KMDOD ARM64 objects with parent-supplied WDK/SDK headers.
MS-PL. No download, link, signing, package, device access or installation.
"""
import argparse
from pathlib import Path
import subprocess
import shutil
import json
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--include',action='append',required=True,type=Path,help='repeat for km, shared, um, kernel CRT and toolchain support paths')
p.add_argument('--output',required=True,type=Path,help='new output directory; must not already exist')
p.add_argument('--compiler',default='clang-cl')
a=p.parse_args()
r=Path(__file__).resolve().parent
includes=[x.resolve() for x in a.include]
required=['ntddk.h','dispmprt.h','d3dkmddi.h','d3dkmthk.h','winddi.h','windef.h','wingdi.h','winerror.h','initguid.h','stdio.h']
missing=[h for h in required if not any((d/h).is_file() for d in includes)]
if missing:p.error('missing headers in supplied include directories: '+', '.join(missing))
compiler=shutil.which(a.compiler)
if not compiler:p.error('compiler not found: '+a.compiler)
if not a.output.resolve().is_relative_to(r):p.error('output must remain inside drivers/bky-display')
a.output.mkdir(parents=True,exist_ok=False)
out=a.output.resolve()
commands=[]
for source in ['bdd.cxx','bdd_ddi.cxx','bdd_dmm.cxx','bdd_util.cxx','bltfuncs.cxx','blthw.cxx','memory.cxx']:
    cmd=[compiler,'--target=aarch64-pc-windows-msvc','/nologo','/c','/kernel','/Zl','/GR-','/GS','/W4',
         '/DBKY_NATIVE_RGBA=1','/D_ARM64_','/DARM64','/D_WIN64','/D_KERNEL_MODE','/DNTDDI_VERSION=0x0A000010',
         '/D_WIN32_WINNT=0x0A00','/DWINVER=0x0A00','/DDBG=1',
         *['/I'+str(d) for d in includes],'/Fo'+str(out/(source+'.obj')),str(r/'KMDOD'/source)]
    commands.append(cmd)
    (out/'commands.json').write_text(json.dumps(commands,indent=2)+'\n')
    result=subprocess.run(cmd,capture_output=True,text=True)
    (out/(source+'.log')).write_text(result.stdout+result.stderr)
    if result.returncode:raise SystemExit('Compile failed: '+source+'; see '+str(out/(source+'.log')))
print('ARM64 objects compiled; no SYS link/package attempted. Logs: '+str(out))
