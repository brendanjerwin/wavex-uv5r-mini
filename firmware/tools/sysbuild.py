"""WaveX Mini / wavexradio.com: the system part of the build (build.py calls build_system).

The system: WaveX Mini's own code (src/wavex) with Open UV-5R Mini's drivers, stores, start-up and FM receiver glue
(src/open), linked at 0x01E06000 by src/wavex/system.ld with JieLi's FM and DAC libraries (cpu.a, media.a: LLVM
bitcode, optimised at the link; Apache-2.0, LICENSE-jieli.txt). Then the image: Open's core at 0x01E00100, the system at
0x01E06000, 0xFF between.

JieLi's libraries come from their public SDK, Jieli-Tech/fw-AC63_BT_SDK at fdc018d (2025-03-18), cpu/br23/liba/:
WX_JIELI names that folder (default ../ref/jieli-sdk/cpu/br23/liba beside the repo). The build checks their SHA-256,
so a different library is never linked by mistake.
"""
import glob
import hashlib
import os
import struct
import zlib

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TC = os.environ.get('PI32V2_TOOLS', os.path.join(HERE, '..', 'toolchain', 'pi32v2-llvm-23.1.8-1-linux-x64', 'bin'))
OPEN_SYS = ['start.S', 'board.c', 'variant/{kind}.c', 'app/scratch.c', 'radio/tones.c',
            'store/calib.c', 'store/channels.c', 'store/settings.c',
            'driver/adc.c', 'driver/backlight.c', 'driver/bk4819.c', 'driver/crash.c', 'driver/extflash.c', 'driver/flash.c',
            'driver/gpio.c', 'driver/io.c', 'driver/irq.c', 'driver/keyboard.c', 'driver/ledpwm.c', 'driver/mem.c',
            'driver/spi1.c', 'driver/st7735s.c', 'driver/system.c', 'driver/uart.c', 'driver/wire.c',
            'platform/jl_sdk/fmrx.c', 'platform/jl_sdk/fm_glue.c', 'radio/rds.c',
            'bt/gatt.c', 'bt/smp.c', 'platform/jl_sdk/bt_le.c']      # 0.2.0: their Bluetooth layer (BLE, one phone or PC)
OPEN_LTO = ['platform/jl_sdk/bt_glue.c']     # bitcode, so the link drops what the controller's settings switch off
# Open UV-5R Mini's switches for those files: their FM receiver on, their FM transmitter and Bluetooth on (0.2.0), paired phones only
FM_FLAGS = ['-DAPP_FM_ENABLE=1', '-DAPP_FMTX_ENABLE=0', '-DBT_LE_ENABLE=1', '-DBT_PAIRED_ONLY=1']
JIELI = os.environ.get('WX_JIELI', os.path.join(HERE, '..', 'ref', 'jieli-sdk', 'cpu', 'br23', 'liba'))
JIELI_SHA256 = {'cpu.a': 'ab64317f6f697a804b7c672f5215e5e92d37b9926c19e3714e989b8a02101c4c',
                'media.a': 'dba153b525eb654fd055a4a0e130471f148f835319960bdf28188b7da228a4e9',
                'btctrler.a': 'f63db0097b5d41096b3228ca038898f317694d6d293d1ba48beddfab85778869'}
CORE_START, SYSTEM_START, SYSTEM_END = 0x01E00100, 0x01E06000, 0x01E52000
FLASH2, FLASH2_END = 0x01E52000, 0x01E77000     # the big constants (system.ld)
SLOT_V005 = 0x77D4C


def build_blob(out, kind, run):
    """FAST UPDATE's sector (src/wavex/fup): linked for RAM, at most 4 KB, no variables; -> fup.bin. It goes with
    the package, not into the system: the radio gets it over the cable behind the new system."""
    d = os.path.join(out, 'fup')
    os.makedirs(d, exist_ok=True)
    cc = [os.path.join(TC, 'clang'), '--target=pi32v2']
    run(cc + ['-DFUP_KIND=%d' % (2 if kind == 'nrfb' else 1), '-c', 'src/wavex/fup/blob.S', '-o', os.path.join(d, 'head.o')])
    run(cc + ['-Oz', '-ffreestanding', '-fno-builtin', '-ffunction-sections', '-std=c11', '-Wall', '-Wextra', '-Isrc/shim', '-Isrc/open', '-Isrc',
              '-c', 'src/wavex/fup/blob.c', '-o', os.path.join(d, 'blob.o')])
    elf = os.path.join(d, 'blob.elf')
    run([os.path.join(TC, 'ld.lld'), '-T', 'src/wavex/fup/blob.ld', '--gc-sections', os.path.join(d, 'head.o'), os.path.join(d, 'blob.o'), '-o', elf])
    run([os.path.join(TC, 'llvm-objcopy'), '-O', 'binary', elf, os.path.join(d, 'blob.bin')])
    b = open(os.path.join(d, 'blob.bin'), 'rb').read()
    assert len(b) <= 4096 and b[:4] == b'OUS1' and b[0x40:0x50] == b'\xFF' * 16
    open(os.path.join(out, 'fup.bin'), 'wb').write(b + b'\xFF' * (4096 - len(b)))
    print('fast update sector: %d of 4096 bytes' % len(b))


def build_system(out, kind, run, compile_all, base, core):
    build_blob(out, kind, run)
    srcs = ['src/open/' + s.format(kind=kind) for s in OPEN_SYS] + sorted(glob.glob('src/wavex/*.c', root_dir=HERE))
    objs = compile_all(srcs, os.path.join(out, 'sys'), base + ['-Isrc'] + FM_FLAGS)
    objs += compile_all(['src/open/' + s for s in OPEN_LTO], os.path.join(out, 'sys'), base + ['-Isrc', '-flto'] + FM_FLAGS)
    builtins = glob.glob(os.path.join(TC, '..', 'lib', 'clang', '*', 'lib', 'pi32v2', 'libclang_rt.builtins.a'))
    libs = []
    for name, want in JIELI_SHA256.items():
        path = os.path.join(JIELI, name)
        assert os.path.exists(path), 'JieLi library not found: %s (set WX_JIELI to fw-AC63_BT_SDK/cpu/br23/liba)' % path
        got = hashlib.sha256(open(path, 'rb').read()).hexdigest()
        assert got == want, 'JieLi library %s is not the one tested (fdc018d): sha256 %s' % (name, got)
        libs.append(path)
    elf = os.path.join(out, 'system.elf')
    # as Open UV-5R Mini links them: two of the libraries' calls wrapped by their glue (fm_glue.c)
    run([os.path.join(TC, 'ld.lld'), '-T', 'src/wavex/system.ld', '--gc-sections', '-Map', os.path.join(out, 'system.map'),
         '--wrap=clk_set_default_osc_cap', '--wrap=ccm_memory_v2']
        + objs + ['--start-group'] + libs + ['--end-group'] + builtins + ['-o', elf])
    # (0.2.0) a variable named ..._code or ..._const is taken by system.ld's patterns for JieLi's sections and would sit in
    # the flash, never written: rename it
    for l in open(os.path.join(out, 'system.map')):
        w = l.split()
        assert not (len(w) > 4 and 'src_wavex' in l and ':(.bss.' in l and int(w[0], 16) >= 0x01E00000), 'a variable in the flash: ' + w[4]
    run([os.path.join(TC, 'llvm-objcopy'), '-O', 'binary', '--gap-fill=0xFF', elf, os.path.join(out, 'system.bin')])
    print(run([os.path.join(TC, 'llvm-size'), '-A', elf]).strip())
    sysb = open(os.path.join(out, 'system.bin'), 'rb').read()
    # the header the core checks (module/map.h SysHead_t)
    magic, layout, k, entry, end = struct.unpack_from('<5I', sysb, 0)
    assert magic == 0x3153554F and layout == 4, 'bad system header'
    assert k == (2 if kind == 'nrfb' else 1), 'wrong kind in the header'
    assert SYSTEM_START <= entry < SYSTEM_END and end <= SYSTEM_END, 'entry or end outside the system'
    assert end <= SYSTEM_END and SYSTEM_START + len(sysb) <= FLASH2_END, 'image too big'
    assert sysb[FLASH2 - SYSTEM_START:][:8] == b'WX2FLASH', 'the second part is missing'
    assert b'WAVEX-UPDATE-MODE/1' in sysb[0x40:0x80], 'marker missing'
    # (0.2.7) the header's unused word: this build's own number, the CRC-32 of the rest; the radio tells it (area 0), so the
    # installer knows that the new one runs
    sysb = sysb[:0x14] + struct.pack('<I', zlib.crc32(sysb[:0x14] + bytes(4) + sysb[0x18:])) + sysb[0x18:]
    open(os.path.join(out, 'system.bin'), 'wb').write(sysb)
    app = bytearray(core) + b'\xFF' * (SYSTEM_START - CORE_START - len(core)) + sysb
    assert len(app) <= FLASH2_END - CORE_START <= SLOT_V005
    open(os.path.join(out, 'app.bin'), 'wb').write(app)
    # the emulator's layout (emu/boot_chain.py: <dir>/firmware.bin, core/core.elf, firmware.elf)
    emu = os.path.join(out, 'emu')
    os.makedirs(os.path.join(emu, 'core'), exist_ok=True)
    open(os.path.join(emu, 'firmware.bin'), 'wb').write(app)
    for src, dst in ((os.path.join(out, 'core.elf'), os.path.join(emu, 'core', 'core.elf')), (elf, os.path.join(emu, 'firmware.elf'))):
        with open(src, 'rb') as f, open(dst, 'wb') as g:
            g.write(f.read())
    print('app.bin: %d bytes (core %d, system %d at +0x%X), sha256 %s' % (
        len(app), len(core), len(sysb), SYSTEM_START - CORE_START, hashlib.sha256(app).hexdigest()))
