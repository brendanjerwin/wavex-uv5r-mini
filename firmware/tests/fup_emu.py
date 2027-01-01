#!/usr/bin/env python3
"""WaveX Mini / wavexradio.com: FAST UPDATE's updater as built (fup.bin), its machine code in the CPU emulator, with both
flash chips and the screen at their registers: started from the running system, and at power-on after a power cut.
  fup_emu.py BUILDDIR [sectors] [picture.ppm]"""
import os, struct, sys, zlib
sys.path.insert(0, os.path.dirname(os.environ['WX_EMU']))
import uv5r_emu as E
d, n = sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 3
app, blob = open(d + '/app.bin', 'rb').read(), open(d + '/fup.bin', 'rb').read()
sysb = app[0x5F00:][:n * 4096]
sysb += b'\xFF' * (-len(sysb) % 32)


def crypt(at, data):
    out = bytearray(data)
    for i in range(len(out)):
        if not i & 31:
            key = (0xB50F ^ (at + i - 0x4000) >> 2) & 0xFFFF
        out[i] ^= key & 255
        key = (key << 1 ^ (0x1021 if key & 0x8000 else 0)) & 0xFFFF
    return bytes(out)


def at(off):
    return 0xC9000 + off if off < 0x37000 else 0x174000 + off - 0x37000 if off < 0x43000 else 0x1C0000 + off - 0x43000


ext = bytearray(b'\x5A' * 0x200000)
for i in range(0, len(sysb), 4096):
    ext[at(i):at(i) + len(sysb[i:i + 4096])] = sysb[i:i + 4096]


class Cut(Exception):
    pass


def go(nor, resumed, cut=None):
    """one start of it; the flash after it, and how it ended"""
    m = E.Machine(os.environ['WX_ISA'], os.path.join(d, 'emu', 'firmware.bin'), log=lambda s: None, ext=bytes(ext)) \
        if 'ext' in E.Machine.__init__.__code__.co_varnames else E.Machine(os.environ['WX_ISA'], os.path.join(d, 'emu', 'firmware.bin'), log=lambda s: None)
    m.ext.mem[:] = ext
    cpu, bus, p = m.cpu, m.bus, m.periph
    region = bus._region
    bus._region = lambda x: (bus.ram, x - 0x02000000) if 0x02000000 <= x < 0x02040000 else region(x)
    m.rom.call = lambda c: c.step()
    st = {'c': [], 'sel': False, 'wel': False, 'ev': 0, 'busy': 0, 'end': None}
    p.regs[0x1E5000] = p.regs[0x1E5040] = 0xFFFF
    p.regs[0x1F0200] = p.regs[0x1E1C00] = 1
    p.regs[0x1E1D00] = 1
    p.read_hooks[0x101000] = lambda b: 0x20

    def deselect():
        c = st['c']
        if not c:
            return
        if c[0] == 6:
            st['wel'] = True
        elif c[0] in (0x20, 0x02) and len(c) >= 4:
            a = c[1] << 16 | c[2] << 8 | c[3]
            assert st['wel'] and 0xA000 <= a < 0x7B000, hex(a)
            st['wel'], st['busy'] = False, 2
            if st['ev'] == cut:
                raise Cut
            st['ev'] += 1
            if c[0] == 0x20:
                nor[a:a + 4096] = b'\xFF' * 4096
            else:
                for i, v in enumerate(c[4:]):
                    nor[a + i] &= v
    old_pa = p.write_hooks[0x1E5000]

    def pa(a, v):
        old_pa(a, v)
        low = not v & 0x2000
        if low and not st['sel']:
            st['c'] = []
        if not low and st['sel']:
            st['sel'] = low
            deselect()
        st['sel'] = low
    p.write_hooks[0x1E5000] = pa

    def con(a, v):
        p.regs[a] = v & ~0xC000 if v & 0x4000 else v

    def buf(a, v):
        assert not p.regs[0x1F0200] & 1 and p.regs[0x1E1C00] & 9 == 9 and p.regs[0x1E1C04] >= 7
        c, out = st['c'], 0xFF
        if p.regs[0x1E1C00] & 0x1000:
            if c[0] == 5:
                out = 1 if st['busy'] else 0
                st['busy'] = max(0, st['busy'] - 1)
            elif c[0] == 0x35:
                out = 0
            elif c[0] == 3:
                st.setdefault('at', 0)
                out = nor[(c[1] << 16 | c[2] << 8 | c[3]) + len(c) - 4]
                c.append(0)
            p.regs[a] = out
        else:
            c.append(v & 255)
        p.regs[0x1E1C00] |= 0x8000
    p.write_hooks[0x1E1C00], p.write_hooks[0x1E1C08] = con, buf

    def restart():
        raise StopIteration
    p.p33_restart = restart
    m.lcd.W = m.lcd.H = 162
    m.lcd.ram = [[0] * 162 for _ in range(162)]
    if resumed:                          # as the core starts what is in the flash
        bus.flash = bytearray(b'\xFF' * 0x100) + bytearray(app)
        bus.flash[0x6000:0x7000] = crypt(0xA000, nor[0xA000:0xB000])
        assert struct.unpack_from('<I', bus.flash, 0x600C)[0] == 0x01E06080
        cpu.pc = 0x01E06080
    else:
        bus.ram[0x1000:0x2000] = blob
        crc = zlib.crc32(sysb)
        bus.ram[0x1040:0x1050] = struct.pack('<4I', 0x424F4A57, len(sysb), crc, 0x424F4A57 ^ len(sysb) ^ crc ^ 0x5A17C0DE)
        cpu.R[0] = 0
        cpu.pc = 0x020010C0
    how = 'end'
    # the delays (ms: a counted loop) are not waited out
    ms = [int(l.split()[0], 16) for l in os.popen('%s/llvm-nm %s/fup/blob.elf' % (os.environ['PI32V2_TOOLS'], d)) if l.split()[-1] == 'ms'][0]

    def skip(c):
        c.pc = c.rets
    m.observe.clear()                    # (the emulator's own watch places are the stock app's)
    cpu.sp = 0xD8F0                      # as the core has it
    m.observe[ms] = skip
    try:
        while True:
            pc = cpu.pc
            ob = m.observe.get(pc)
            if ob:
                ob(cpu)
                if cpu.pc != pc:
                    continue
            cpu.step()
            if cpu.steps > 4000000 * (n + 3):
                raise SystemExit('FAILED: it does not end (pc %x)' % cpu.pc)
    except StopIteration:
        how = 'restart'
    except Cut:
        how = 'cut'
    assert not [k for k in bus.unmapped if not k.startswith('r0000')], dict(bus.unmapped)
    return m, how, st['ev'], cpu.steps


old = bytearray(b'\x33' * 0x100000)
old[0xA000:0xB000] = crypt(0xA000, b'OUS1' + b'\x04\0\0\0' + b'\x02\0\0\0' + bytes(4084))
old[0xA000:0xB000] = crypt(0xA000, blob)            # its first 8 bytes are any system's
want = bytearray(old)
want[0xA000:0xA000 + n * 4096] = crypt(0xA000, sysb + b'\xFF' * (n * 4096 - len(sysb)))
nor = bytearray(old)
nor[0xA000 + 2000] ^= 0x10                       # not the updater itself: it has to write it
m, how, ev, steps = go(nor, False)
assert how == 'restart' and nor == want, (how, [hex(i) for i in range(0x100000) if nor[i] != want[i]][:5])
print('from the running system: right; %d erases and programs, %d steps' % (ev, steps))
if len(sys.argv) > 3:
    with open(sys.argv[3], 'wb') as f:
        f.write(b'P6 128 128 255\n' + b''.join(bytes((v >> 11 << 3, (v >> 5 & 63) << 2, (v & 31) << 3)) for y in range(128) for v in m.lcd.ram[y][32:160]))
for cut in (18, 19, 30, ev - 19):
    nor = bytearray(old)
    nor[0xA000 + 2000] ^= 0x10
    _, how, _, _ = go(nor, False, cut)
    assert how == 'cut'
    _, how, ev2, _ = go(nor, True)
    assert how == 'restart' and nor == want, cut
    print('cut at %d, power on: it carried on, %d more, right' % (cut, ev2))
