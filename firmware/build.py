#!/usr/bin/env python3
"""WaveX Mini build (WaveX / wavexradio.com).

    python3 build.py [--kind nrfb] [--out build]

Two parts, as in Open UV-5R Mini's layout 4 (src/open/module/map.h), linked on their own and put together here:
  core    0x01E00100  Open UV-5R Mini's core, unchanged: the cable update mode first, then the system
  system  0x01E06000  WaveX Mini (src/wavex) on Open UV-5R Mini's drivers and stores (src/open)
Output: build/app.bin (the app slot from 0x01E00100, for app-area offset 0x100), build/core.elf, build/system.elf.
"""
import argparse
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TC = os.environ.get('PI32V2_TOOLS', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'toolchain',
                                                  'pi32v2-llvm-23.1.8-1-linux-x64', 'bin'))   # beside the repo, or set it
CC, LD, OBJCOPY, SIZE = (os.path.join(TC, x) for x in ('clang', 'ld.lld', 'llvm-objcopy', 'llvm-size'))

CORE_SRC = ['core/core.c', 'patch/patch.c', 'update/update.c', 'update/update_radio.c', 'app/scratch.c',
            'variant/{kind}.c', 'board.c', 'ui/font.c', 'ui/helper.c',
            'driver/uart.c', 'driver/flash.c', 'driver/gpio.c', 'driver/keyboard.c', 'driver/st7735s.c',
            'driver/spi1.c', 'driver/extflash.c', 'driver/system.c', 'driver/mem.c', 'driver/io.c']
CORE_ASM = ['core/start.S', 'update/handover.S']
BASE = ['--target=pi32v2', '-Os', '-ffreestanding', '-fno-builtin', '-ffunction-sections', '-fdata-sections',
        '-std=c11', '-Wall', '-Wextra', '-Isrc/shim', '-Isrc/open', '-DSPLIT_IMAGE=1']
if os.environ.get('WX_TRY') == '1':         # see src/wavex/wx.h WX_VERSION
    BASE = BASE + ['-DWX_TRY=1']
CORE_START, SYSTEM_START, SYSTEM_END = 0x01E00100, 0x01E06000, 0x01E52000


def run(cmd):
    r = subprocess.run(cmd, cwd=HERE, capture_output=True, text=True)
    if r.returncode or r.stderr.strip():
        sys.stderr.write(' '.join(cmd) + '\n' + r.stdout + r.stderr)
    if r.returncode:
        sys.exit(1)
    return r.stdout


def compile_all(srcs, out, flags, warn_ok=False):
    objs = []
    for s in srcs:
        o = os.path.join(out, s.replace('/', '_').rsplit('.', 1)[0] + '.o')
        if s.endswith('.S'):
            run([CC, '--target=pi32v2', '-c', s, '-o', o])
        else:
            run([CC] + flags + ['-c', s, '-o', o])
        objs.append(o)
    return objs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--kind', default='nrfb', choices=['nrfb', 'nrf'])
    ap.add_argument('--out', default='build')
    a = ap.parse_args()
    out = os.path.join(HERE, a.out)
    os.makedirs(os.path.join(out, 'core'), exist_ok=True)
    os.makedirs(os.path.join(out, 'sys'), exist_ok=True)
    # the core: Open UV-5R Mini's, their sources and flags
    core_objs = compile_all(['src/open/' + s.format(kind=a.kind) for s in CORE_SRC + CORE_ASM],
                            os.path.join(out, 'core'), BASE + ['-DCORE_BUILD=1'])
    run([LD, '-T', 'src/open/core/core.ld', '--gc-sections'] + core_objs + ['-o', os.path.join(out, 'core.elf')])
    run([OBJCOPY, '-O', 'binary', os.path.join(out, 'core.elf'), os.path.join(out, 'core.bin')])
    print(run([SIZE, os.path.join(out, 'core.elf')]).strip())
    core = open(os.path.join(out, 'core.bin'), 'rb').read()
    assert len(core) <= SYSTEM_START - CORE_START, 'core too big'
    if not os.path.exists(os.path.join(HERE, 'src/wavex/system.ld')):
        print('core only (no system yet)')
        return
    from sysbuild import build_system   # noqa: E402  (tools/, ours)
    build_system(out, a.kind, run, compile_all, BASE, core)


if __name__ == '__main__':
    sys.path.insert(0, os.path.join(HERE, 'tools'))
    main()
