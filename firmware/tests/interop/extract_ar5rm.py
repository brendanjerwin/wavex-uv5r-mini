"""WaveX Mini / wavexradio.com: the AR-5RM TEXT app's own receive code for the interop cross-test (tests/interop).

    python3 -I extract_ar5rm.py LOGIC.RS OUT.RS

Copies checksum, scramble, finish_join and take_packet out of the app's logic.rs (read-only, nothing else of it), with
stand-ins for what they use, into OUT.RS in a scratch folder, which run.sh compiles there and deletes. Nothing of the
app is kept in this repository."""
import sys

src = open(sys.argv[1]).read()


def fn(name):
    i = src.index('fn ' + name + '(')
    return src[i:src.index('\n}\n', i) + 3]


out = '''#![allow(dead_code, unused, non_snake_case, static_mut_refs)]
const PACKET: usize = 32; const CHECK_AT: usize = 29; const MAGIC: u8 = 0xB5; const CHARS: usize = 25; const MAX_LEN: usize = 50;
const STATUS_RECEIVED: u8 = 1; const STATUS_DELIVERED: u8 = 2; const CHIME_NEW: u8 = 1; const CHIME_DELIVERED: u8 = 2;
macro_rules! tally { ($e:expr) => { $e += 1 } }
struct Api {}
struct State { rx_buf: [u8; 32], n_bad: u32, n_ok: u32, n_got: u32, pending: bool, me: u8, out_id: u8, chime_due: u8,
    has_last: bool, last_from: u8, last_id: u8, join_active: bool, join_from: u8, join_id: u8, join_total: u8, join_have: u8,
    join: [u8; 50], join_age: u32, text: [u8; 51], shown: bool, delivered: bool, reply: bool, reply_to: u8, reply_id: u8 }
fn end_send(_a: &Api, s: &mut State, st: u8, _n: &[u8]) { s.pending = false; s.delivered = st == STATUS_DELIVERED; }
fn store(_a: &Api, s: &mut State, t: &[u8], _st: u8, _id: u8) { s.text = [0; 51]; s.text[..t.len()].copy_from_slice(t); s.shown = true; }
fn set_notice(_s: &mut State, _t: &[u8]) {}
fn schedule_reply(_a: &Api, s: &mut State, to: u8, id: u8, _after: u32) { s.reply = true; s.reply_to = to; s.reply_id = id; }
'''
out += ''.join(fn(n) for n in ('checksum', 'scramble', 'finish_join', 'take_packet'))
out += '''
static mut S: State = State { rx_buf: [0; 32], n_bad: 0, n_ok: 0, n_got: 0, pending: false, me: 0, out_id: 0, chime_due: 0,
    has_last: false, last_from: 0, last_id: 0, join_active: false, join_from: 0, join_id: 0, join_total: 0, join_have: 0,
    join: [0; 50], join_age: 0, text: [0; 51], shown: false, delivered: false, reply: false, reply_to: 0, reply_id: 0 };
/// 1: a text shown, 2: a reply scheduled, 4: ours delivered
#[no_mangle] pub extern "C" fn ar_take(p: *const u8) -> i32 { unsafe {
    let s = &mut S;
    for i in 0..32 { s.rx_buf[i] = *p.add(i); }
    s.shown = false; s.reply = false; s.delivered = false;
    take_packet(&Api {}, s);
    s.shown as i32 | (s.reply as i32) << 1 | (s.delivered as i32) << 2 } }
#[no_mangle] pub extern "C" fn ar_text() -> *const u8 { unsafe { S.text.as_ptr() } }
#[no_mangle] pub extern "C" fn ar_wait(me: u8, id: u8) { unsafe { S.pending = true; S.me = me; S.out_id = id; } }
'''
open(sys.argv[2], 'w').write(out)
