"""WaveX Mini / wavexradio.com: the WaveX UV-32's own TEXT receive code for the interop cross-test (tests/interop).

    python3 -I extract_uv32.py BODY.C OUT.C

Copies t_scramble, t_sum and t_take out of a UV-32 firmware's body.c (read-only, nothing else of it), and the lines of
t_transmit that finish a packet (as uv_seal), with stand-ins for what they call, into OUT.C in a scratch folder: tests/interop/run.sh compiles it there and deletes it. Nothing
of the UV-32 is kept in this repository."""
import sys

src = open(sys.argv[1]).read()


def fn(name, ret):
    i = src.index('static ' + ret + ' ' + name + '(')
    j = src.index('\n}\n', i) + 3
    return src[i:j]


out = ['#include <stdint.h>', '#include <string.h>',
       '#define T_CHARS 25u', '#define T_MAX 50u',
       'enum { TS_NONE, TS_GOT, TS_SENDING, TS_OK, TS_FAIL };',
       'uint8_t t_rx[32], t_join[T_MAX];',
       'uint32_t t_now, t_me, t_outid, t_pending, t_reply_due, t_reply_at, t_reply_to, t_reply_id, t_join_act,'
       ' t_join_from, t_join_id, t_join_total, t_join_have, t_join_at, t_has_last, t_last_from, t_last_id, t_nok,'
       ' t_nbad, t_say_due, t_say_slot;',
       'int uv_result; const char *uv_note; char uv_text[T_MAX + 1];',
       'static void t_draw_note(void) {}',
       'static void t_end_send(uint32_t st, const char *note) { uv_result = (int)st; uv_note = note; t_pending = 0; }',
       'static uint32_t t_store(const uint8_t *s, uint32_t n, uint32_t st) { (void)st; memcpy(uv_text, s, n);'
       ' uv_text[n] = 0; uv_result = 100; return 0; }',
       'static void bt_line(char c, const char *s, uint32_t n) { (void)c; (void)s; (void)n; }',
       'static void t_set_note(const char *s) { uv_note = s; }',
       'static void bl_wake(void) {}',
       fn('t_scramble', 'void'), fn('t_sum', 'uint32_t'), fn('t_take', 'void').replace('static void t_take', 'void t_take')]
# t_transmit's own lines that finish a packet before it goes to the FIFO (from p[0] = 0xB5 to t_scramble(p))
tx = fn('t_transmit', 'uint32_t')
a = tx.index('p[0] = 0xB5;')
b = tx.index('t_scramble(p);', a) + len('t_scramble(p);')
out.append('void uv_seal(uint8_t *p)\n{\n    ' + tx[a:b].strip() + '\n}')
open(sys.argv[2], 'w').write('\n'.join(out) + '\n')
