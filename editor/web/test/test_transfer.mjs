// transfer.js: writes that are cut off anywhere, reading again with unsaved changes, restoring a backup.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import * as cp from '../codeplug.js';
import { MIRROR, State } from '../editor.js';
import { carry, list_blocks, list_differs, steps, walk } from '../transfer.js';
import { Radio } from '../radio.js';
import { FakeSerial } from './fakeserial.mjs';

const ascii = s => Uint8Array.from(s, c => c.charCodeAt(0));
const pad = (s, n) => { const o = new Uint8Array(n); o.set(ascii(s)); return o; };
const u16 = (b, a) => b[a] | b[a + 1] << 8;
const eq = (a, b) => cp.sameBytes(a, b);
/** the same codeplug to the radio: settings by value (an erased one reads as its default), and without what is left in the
 * records and names of channels that are not in use */
const alike = (a, b) => {
  const f = x => { const o = Uint8Array.from(x); for (let n = 0; n < cp.ALL; n++) if (cp.editable(n) && o[cp.FLAGS + 4 * n] === 0xFF) for (const [p, k] of cp.parts(n)) o.fill(0xFF, p, p + k); return o; };
  const m = x => { for (const d of cp.MENU) for (const [p, q] of cp.menu_ranges(d)) x.fill(0, p, q); for (const [p, q] of cp.list_areas()) x.fill(0, p, q); x.fill(0, 0x10EE, 0x10F0);
    for (const [p, k] of Object.values(cp.RPT_NAMES)) x.fill(0, p, p + 16 * k); return x; };
  return JSON.stringify([cp.menu(a), cp.lists(a), cp.rpt_names(a)]) === JSON.stringify([cp.menu(b), cp.lists(b), cp.rpt_names(b)]) && eq(m(f(a)), m(f(b)));
};
function rng(a) {
  const next = () => { a = a + 0x6D2B79F5 >>> 0; let t = a; t = Math.imul(t ^ t >>> 15, t | 1); t ^= t + Math.imul(t ^ t >>> 7, t | 61); return ((t ^ t >>> 14) >>> 0) / 4294967296; };
  return n => Math.floor(next() * n);
}
const RPT = { sub: '', gw: '', freq: '439.4', duplex: 0, acc: 0, utc: 0, continent: 0, country: 3, area: 7 };
const rpt = (img, k, name = 'R' + k) => cp.set_repeater(img, null, { ...RPT, name, call: `DB${k % 10}${String.fromCharCode(65 + k / 10 % 26, 65 + k / 260 % 26)} B` });
const csl = (img, k, name = 'N' + k) => cp.set_callsign(img, null, { name, call: `REF${String(k).padStart(3, '0')}AL`, comment: '' });
function radioImage(entries = 14) {
  let img = new Uint8Array(cp.IMAGE_SIZE).fill(0xFF);
  for (let i = 0; i < cp.RPT_N; i++) img.set(cp.RPT_FREE, cp.rpt_addr(i));
  for (let i = 0; i < cp.CSL_N; i++) img.set(cp.CSL_FREE, cp.csl_addr(i));
  img.set(pad('Europe', 16), 0x4A000); img.set(pad('DL', 16), 0x4A100 + 48); img.set(pad('BY', 16), 0x4AB00 + 112);
  for (let i = 0; i < entries; i++) img = rpt(csl(img, i), i);
  for (let n = 0; n < 20; n++) img = cp.edit(img, n, { mode: 'FM', name: 'CH' + n, freq: '145.5' });
  for (let g = 0; g < cp.GROUPS; g++) img = cp.set_group(img, g, '');
  img[0x2B0] = img[0x1A60] = 0;                                 // MY callsign 1, no TX message
  return img;
}

/** the radio's own rebuild at power-on, line by line (0xC0082F68 / 0xC0084882): the entries it lists, or null where it
 * gives up: it then erases the callsign list, or shows no repeaters */
function boot(img, kind) {
  const [addr, n, size, ht, used] = cp.KINDS[kind], out = [];
  for (let i = u16(img, ht), turns = 0; i !== 0xFFFF; turns++) {
    assert.ok(turns < 5000, 'the radio would hang');
    if (i >= n || out.length >= (kind === 'csl' ? 301 : 1500)) return null;
    if (used(img.subarray(addr(i), addr(i) + size))) out.push(i);
    i = u16(img, addr(i) + size - 2);
  }
  return out;
}
/** every state between two codeplugs, as a write cut off after each block leaves it */
function* states(held, want) {
  const mem = Uint8Array.from(held);
  for (const [a, d] of steps(held, want)) { mem.set(d, a); yield mem; }
  assert.ok(eq(mem, want));
}
function safe(mem, held, want, what) {
  for (const kind of Object.keys(cp.KINDS)) {
    const got = boot(mem, kind); assert.ok(got, `${what}: the radio rejects the ${kind} list`);
    const [addr, , size] = cp.KINDS[kind], old = boot(held, kind) || [], nw = new Set(boot(want, kind)), now = new Set(got);
    for (const i of got) assert.ok([held, want].some(x => cp.sameBytes(mem, x, addr(i), addr(i), size - 4)), `${what}: ${kind} ${i} is neither old nor new`);
    assert.ok(old.filter(i => nw.has(i) && !now.has(i)).length <= 1, `${what}: the ${kind} list is short of more than the entry being moved`);
  }
  for (const n of cp.changed(held, want)) {
    if (mem[cp.FLAGS + 4 * n] !== 0xFF) assert.ok(cp.channel(mem, n).freq !== 0xFFFFFFFF, `${what}: channel ${n} is in use but empty`);
  }
}
/** what a random session in the editor does to the lists */
function session(img, r, k) {
  for (let j = 0; j < k; j++) {
    const kind = r(2) ? 'csl' : 'rpt', order = cp.chain(img, kind), i = order[r(order.length)];
    const what = order.length ? r(4) : 0;
    try {
      if (what === 0) img = (kind === 'csl' ? csl : rpt)(img, 100 + r(200));
      else if (what === 1) img = cp.list_delete(img, kind, i);
      else if (what === 2) for (let m = r(6) + 1; m; m--) img = cp.list_move(img, kind, i, r(2) ? 1 : -1);
      else if (kind === 'csl') img = cp.set_callsign(img, i, { ...cp.callsign(img, i), name: 'X' + j });
      else img = cp.set_repeater(img, i, { ...cp.repeater(img, i), name: 'X' + j, freq: '439.5' });
    } catch (e) { if (!(e instanceof cp.CodeplugError)) throw e; }                // a callsign that is there already
  }
  return img;
}

test('a write cut off after any block leaves lists the radio can read, and is finished by the next one', () => {
  const img = radioImage(), r = rng(5);
  const cases = { 'csl add': csl(img, 50), 'csl first': cp.list_delete(img, 'csl', 0), 'csl middle': cp.list_delete(img, 'csl', 6),
    'csl last': cp.list_delete(img, 'csl', 13), 'csl move': cp.list_move(img, 'csl', 5, 1), 'rpt add': rpt(img, 50), 'rpt middle': cp.list_delete(img, 'rpt', 6),
    'rpt move': cp.list_move(img, 'rpt', 5, -1), 'channel': cp.edit(cp.edit(img, 3, null), 70, { mode: 'FM', name: 'NEW', freq: '146' }),
    'all gone': Array.from({ length: 14 }, (_, i) => i).reduce((x, i) => cp.list_delete(cp.list_delete(x, 'csl', i), 'rpt', i), img) };
  for (let k = 0; k < 250; k++) cases['random ' + k] = session(img, r, 1 + r(25));
  let n = 0;
  for (const [name, want] of Object.entries(cases)) {
    let k = 0;
    if (eq(img, want)) continue;
    for (const mem of states(img, want)) {
      const what = `${name}, block ${++k}`; n++;
      safe(mem, img, want, what);
      const c = carry(img, want, mem, { whole: true });
      assert.deepEqual([c.lost, c.over], [[], []], what); assert.ok(eq(c.img, want), what);
      if (n % 5 === 0 && !eq(mem, want)) for (const m2 of states(mem, want)) safe(m2, mem, want, what + ', finishing');
      if (n % 7 === 0 && !eq(mem, img)) for (const m2 of states(mem, carry(mem, img, mem).img)) safe(m2, mem, img, what + ', going back');
    }
  }
  assert.ok(n > 2000, String(n));
});

test('full lists in a new order, and a broken list', () => {
  let img = radioImage(0);
  const order = { csl: [...Array(cp.CSL_N).keys()], rpt: [...Array(cp.RPT_N).keys()] }, r = rng(8), want = {};
  for (const kind of ['csl', 'rpt']) {
    const [addr] = cp.KINDS[kind], one = cp.KINDS[kind][5].slice();
    if (kind === 'csl') { one.set(pad('N', 16)); one.fill(0xFF, 0x38, 0x3B); one[0x3B] = 0; } else { one.set(pad('R', 16)); one[0x4B] = 0xEE; }
    for (const i of order[kind]) { if (kind === 'csl') one.set(ascii('A' + String(i).padStart(7, '0')), 16); img.set(one, addr(i)); }
    cp._relink(img, kind, order[kind]);
  }
  cp.check(img);
  const mixed = Uint8Array.from(img);
  for (const kind of ['csl', 'rpt']) cp._relink(mixed, kind, order[kind].map(i => [r(1e9), i]).sort((a, b) => a[0] - b[0]).map(x => x[1]));
  cp.check(mixed);
  let n = 0; for (const mem of states(img, mixed)) { n++; assert.ok(boot(mem, 'csl') && boot(mem, 'rpt')); }
  assert.ok(n < 5000, String(n));
  // links in a loop, and out of range: that list is emptied before its entries are mended
  const good = radioImage();
  for (const [a, v] of [[cp.csl_addr(5) + 62, 2], [cp.csl_addr(5) + 62, 300], [cp.CSL_HT, 700], [cp.rpt_addr(5) + 78, 2], [cp.rpt_addr(5) + 78, 1500]]) {
    const bad = Uint8Array.from(good); bad[a] = v & 255; bad[a + 1] = v >> 8;
    const kind = a >= cp.RPT && a < cp.RPT_HT ? 'rpt' : 'csl'; assert.equal(walk(bad, kind), null);
    const c = carry(bad, good, bad); assert.ok(eq(c.img, good));
    for (const mem of states(bad, c.img)) assert.ok(boot(mem, kind));
  }
});

// ------------------------------------------------------------ the whole way, through the page's API

const hex = b => Array.from(b, x => x.toString(16).toUpperCase().padStart(2, '0')).join('');
const answers = (c, s) => {
  if (c === 'ID') return 'ID TH-D74';
  const m = /^ZR ([0-9A-F]{8}),([0-9A-F]+)$/.exec(c), a = m && parseInt(m[1], 16) - MIRROR;
  return m ? 'ZR ' + hex(s.mem.slice(a, a + parseInt(m[2], 16))) : undefined;
};
const port = { getInfo: () => ({ usbVendorId: 0x2166, usbProductId: 0x600B }) };
// fast: reads straight from the memory; the way over ZR text has its own tests, and takes half a second each time
const { block } = Radio.prototype;
Radio.prototype.block = async function (a, n) { return this.s.fast ? this.s.mem.slice(a - MIRROR, a - MIRROR + n) : block.call(this, a, n); };
/** a radio that stays the same one over several connections; next: how the next connection fails */
function bench(mem, fast = false) {
  const b = { mem: Uint8Array.from(mem), next: null, writes: 0, kept: [], names: [] };
  b.st = new State({ serial: { getPorts: async () => [port] }, keep: async (n, d) => { b.kept.push(Uint8Array.from(d)); b.names.push(n); }, openLink: async () => {
    const s = new FakeSerial(b.mem, { answers }), how = b.next, write = s.write.bind(s), read = s.read.bind(s); b.next = null; b.last = s;
    s.mem = b.mem; s.fast = fast; let w = 0;
    s.write = async x => {
      if (s.gone) throw Object.assign(new Error('gone'), { name: 'NetworkError' });
      if (x[0] === 0x57 && x.length === 261) {
        b.writes = ++w;
        if (how && how.at === w) {
          if (how.kind === 'nak') { s.log.push(['W', 0]); s.out = Uint8Array.of(0x15); return; }
          if (how.kind === 'silent') { await write(x); s.out = new Uint8Array(0); return; }
          if (how.kind === 'cable after') await write(x);
          s.gone = true; throw Object.assign(new Error('gone'), { name: 'NetworkError' });
        }
      }
      return write(x);
    };
    s.read = async n => {
      const d = await read(n);
      if (how && how.kind === 'misread' && w && n === 261) { if (how.at-- === 1) d[100] ^= 1; }
      return d;
    };
    return s;
  } });
  b.go = async (path, body = {}) => { b.st.post(path, JSON.stringify(body)); await b.st.running; return b.st.job; };
  return b;
}
const everything = st => {
  const P = (p, o) => st.post(p, JSON.stringify(o));
  P('/api/channel', { n: 3, form: { mode: 'FM', name: 'EDIT', freq: '146' } });
  P('/api/channel', { n: 4, form: null });
  P('/api/channel', { n: 1000, form: { mode: 'FM', name: 'LOW', freq: '144' } });
  P('/api/group', { g: 2, name: 'My group' });
  P('/api/setting', { id: '992', value: 7 }); P('/api/setting', { id: '996', value: 25 }); P('/api/setting', { id: '900', value: 0 });
  P('/api/setting', { id: '672', value: 5 }); P('/api/setting', { id: '662', value: 3 }); P('/api/list', { list: 'fm', i: 2, key: 'freq', value: '101.1' });
  P('/api/list', { list: 'phrases', i: 1, key: 'text', value: 'Hello' }); P('/api/list', { list: 'mycall', i: null, key: 'pick', value: 2 });
  P('/api/callsign', { i: null, form: { name: 'x', call: 'DCS001AL', comment: '' } }); P('/api/dlist', { kind: 'csl', op: 'delete', i: 5 });
  P('/api/dlist', { kind: 'rpt', op: 'down', i: 5 }); P('/api/rptname', { kind: 'area', j: 9, name: 'Hessen' });
};

test('every kind of edit survives reading again', async () => {
  const img = radioImage(), b = bench(img); await b.go('/api/read');
  everything(b.st);
  const mine = b.st.img, labels = b.st.changes().map(x => x.label);
  let j = await b.go('/api/read', { keep: true });
  assert.ok(eq(b.st.img, mine) && !j.warn && /Your changes are kept/.test(j.note), j.note); assert.deepEqual(b.st.changes().map(x => x.label), labels);
  for (const [path, body] of [['/api/group', { g: 2, name: 'My group' }], ['/api/setting', { id: '992', value: 7 }]]) {       // one alone
    const c = bench(img); await c.go('/api/read'); c.st.post(path, JSON.stringify(body)); const m = c.st.img;
    await c.go('/api/read', { keep: true }); assert.ok(eq(c.st.img, m)); assert.equal(c.st.changes().length, 1);
  }
  // meanwhile the radio changed other things, some of the same things, and its lists
  b.mem = cp.set_menu(cp.set_group(cp.edit(b.mem, 3, { mode: 'FM', name: 'RADIO', freq: '147' }), 7, 'Theirs'), '995', '55');
  b.mem = csl(cp.set_menu(b.mem, '992', 9), 77); b.mem = cp.list_delete(b.mem, 'rpt', 0);
  j = await b.go('/api/read', { keep: true });
  assert.match(j.note, /Also changed on the radio meanwhile, yours replaces it: channel 003; 992 /); assert.match(j.note, /Not taken over: repeater list: the new order\./); assert.ok(j.warn);
  const i = b.st.img, val = id => cp.menu_value(i, cp.MENU_BY_ID.get(id)); cp.check(i);
  assert.ok(cp.channel(i, 3).name === 'EDIT' && cp.group_name(i, 7) === 'Theirs' && cp.group_name(i, 2) === 'My group' && val('992') === 7 && val('995') === '55');
  assert.deepEqual(cp.chain(i, 'csl').map(k => cp.callsign(i, k).call).slice(-3), ['REF013AL', 'REF077AL', 'DCS001AL']);
  assert.ok(!cp.chain(i, 'csl').some(k => cp.callsign(i, k).call === 'REF005AL') && !cp.chain(i, 'rpt').includes(0));
  assert.equal((await b.go('/api/write')).error, ''); assert.ok(eq(b.mem, i));
});

test('list edits on top of a list that was edited on the radio', () => {
  const img = radioImage(), at = (x, i) => cp.callsign(x, i).call;
  const theirs = cp.set_callsign(cp.list_delete(csl(csl(img, 60), 61), 'csl', 4), 6, { name: 'THEIRS', call: 'REF006AL', comment: '' });
  let mine = csl(csl(img, 60), 62);                                              // 60: added in both
  mine = cp.set_callsign(mine, 6, { name: 'MINE', call: 'REF006AL', comment: '' });      // changed in both
  mine = cp.set_callsign(mine, 7, { name: 'MINE', call: 'REF007AL', comment: '' });      // only here
  mine = cp.set_callsign(mine, 4, { name: 'MINE', call: 'REF004AL', comment: '' });      // deleted there
  mine = cp.list_delete(mine, 'csl', 8);
  const { img: out, lost, over } = carry(img, mine, theirs); cp.check(out);
  assert.deepEqual(over, []); assert.deepEqual(lost, ['change callsign list REF004AL MINE', 'change callsign list REF006AL MINE']);
  assert.deepEqual(cp.chain(out, 'csl').map(i => at(out, i)), ['REF000AL', 'REF001AL', 'REF002AL', 'REF003AL', 'REF005AL', 'REF006AL', 'REF007AL',
    'REF009AL', 'REF010AL', 'REF011AL', 'REF012AL', 'REF013AL', 'REF060AL', 'REF061AL', 'REF062AL']);
  assert.ok(cp.callsign(out, 6).name === 'THEIRS' && cp.callsign(out, 7).name === 'MINE');
  // the radio's own new order stays, and the page's is not lost without a word
  const moved = carry(img, cp.list_move(img, 'csl', 3, 1), cp.list_move(img, 'csl', 9, -1));
  assert.ok(!list_differs(moved.img, cp.list_move(img, 'csl', 9, -1), 'csl')); assert.deepEqual(moved.lost, ['callsign list: the new order']);
  // random edits on both sides: always lists the radio takes, and nothing disappears without a word
  const r = rng(11);
  for (let k = 0; k < 400; k++) {
    const a = session(img, r, 1 + r(8)), b = session(img, r, 1 + r(8)), c = carry(img, a, b); cp.check(c.img);
    for (const kind of ['csl', 'rpt']) {
      const has = (x, i) => cp.chain(x, kind).includes(i), [addr, , size] = cp.KINDS[kind];
      if (!list_differs(img, a, kind)) { assert.ok(!list_differs(c.img, b, kind)); continue; }
      const body = (x, i) => hex(x.slice(addr(i), addr(i) + size - 4)), all = new Set(cp.chain(c.img, kind).map(i => body(c.img, i)));
      const miss = cp.chain(a, kind).filter(i => (!has(img, i) || body(a, i) !== body(img, i)) && !all.has(body(a, i)));
      const back = cp.chain(img, kind).filter(i => !has(a, i) && has(b, i) && cp.chain(c.img, kind).includes(i) && body(c.img, i) === body(img, i));
      assert.ok(miss.length + back.length <= c.lost.length, JSON.stringify([kind, miss, back, c.lost]));
    }
  }
});

test('a write that fails at any block: read again, write again, or restore the backup', async () => {
  const img = radioImage(); let n = 0;
  const probe = bench(img); await probe.go('/api/read'); everything(probe.st); const want = probe.st.img; await probe.go('/api/write');
  assert.ok(eq(probe.mem, want)); const total = probe.writes; assert.ok(total > 12);
  const seen = [], load = b => b.st.load(Uint8Array.from(b.mem), 'Radio', true);           // (as a read does, without its two seconds)
  const one = async (kind, at) => {
    const b = bench(img, true); load(b); b.st.img = want;
    b.next = { kind, at }; const what = `${kind} ${at}`;
    let j = await b.go('/api/write');
    if (kind === 'misread' && !j.error) return;                                 // fewer blocks to check than writes
    n++; assert.ok(j.error && j.stale, what); safe(b.mem, img, want, what);
    assert.ok(eq(b.st.img, want), what);
    if (seen.some(x => eq(x, b.mem))) return;                                       // another failure left the same
    const cut = Uint8Array.from(b.mem); seen.push(cut);
    assert.throws(() => b.st.post('/api/restore', b.kept[0]), /broke off/);            // what was read is no longer what is there
    j = await b.go('/api/read', { keep: true }); assert.ok(!j.error && !j.warn && eq(b.st.img, want), what + j.note);
    if (!eq(cut, want)) { j = await b.go('/api/write'); assert.equal(j.error, '', what); assert.equal(b.names[1].endsWith('-unfinished.od74'), !alike(cut, img), what); }
    assert.ok(eq(b.mem, want) && /-\d{6}\.od74$/.test(b.names[0]) && !b.st.unfinished, what);
    b.mem = cut; load(b); assert.ok(eq(b.st.img, cut));                    // or back to the start
    b.st.post('/api/restore', b.kept[0]); assert.ok(alike(b.st.img, img), what);
    if (!alike(cut, img)) { assert.ok(b.st.changes().length); j = await b.go('/api/write'); assert.equal(j.error, '', what); }
    assert.ok(alike(b.mem, img), what);
  };
  const all = ['nak', 'cable before', 'cable after', 'silent', 'misread'].flatMap(kind => Array.from({ length: total }, (_, k) => one(kind, k + 1)));
  await Promise.all(all);                                                          // side by side: they mostly wait
  assert.ok(n > 60 && seen.length >= total, `${n}, ${seen.length}`);
});

test('a list edited on the radio meanwhile is noticed, wherever', async () => {
  const b = bench(radioImage(40)); await b.go('/api/read');
  b.st.post('/api/dlist', JSON.stringify({ kind: 'csl', op: 'delete', i: 2 }));
  b.mem = cp.set_callsign(b.mem, 30, { ...cp.callsign(b.mem, 30), name: 'far away' }); const before = Uint8Array.from(b.mem);
  const j = await b.go('/api/write'); assert.ok(j.stale && /Nothing was written/.test(j.error) && eq(b.mem, before));
  assert.ok(list_blocks('csl').length === 76 && list_blocks('rpt').length === 500);
});

test('restore', async () => {
  const old = radioImage(), b = bench(old), r = rng(3);
  assert.throws(() => b.st.post('/api/restore', old), /Read the radio first/);
  b.st.post('/api/open', old.slice().buffer); assert.throws(() => b.st.post('/api/restore', old), /Read the radio first/);
  const now = bench(old); await now.go('/api/read'); everything(now.st);
  b.mem = Uint8Array.from(now.st.img);
  // everything the editor does not own differs too: calibration, factory data, pairings, logs
  const free = []; for (let a = 0; a < cp.IMAGE_SIZE; a++) if (!cp.area(a)) free.push(a);
  for (const a of free) b.mem[a] = r(256);
  b.mem[0x10EE] = 0x34; b.mem[0x10EF] = 0x12;                                       // no mark: Digital TX Trim of V2.15
  const before = Uint8Array.from(b.mem);
  await b.go('/api/read'); b.st.post('/api/group', '{"g": 9, "name": "unsaved"}');
  let a = b.st.post('/api/restore', old); assert.ok(a.ok && /differences from the backup/.test(a.note) && /another radio/.test(a.note) && a.warn);
  assert.ok(b.st.changes().length > 10 && cp.group_name(b.st.img, 9) === 'GRP-9');
  assert.equal((await b.go('/api/write')).error, '');
  for (const x of free) assert.equal(b.mem[x], before[x], x.toString(16));
  assert.deepEqual([b.mem[0x10EE], b.mem[0x10EF]], [0x34, 0x12]);
  for (const kind of ['csl', 'rpt']) assert.ok(!list_differs(b.mem, old, kind));
  assert.deepEqual(cp.changed(b.mem, old), []); assert.deepEqual(cp.menu(b.mem), cp.menu(old)); assert.deepEqual(cp.lists(b.mem), cp.lists(old));
  await b.go('/api/read'); a = b.st.post('/api/restore', old); assert.match(a.note, /already holds everything/); assert.deepEqual(b.st.changes(), []);
  // not a codeplug, and a backup with parts the editor would refuse
  for (const x of [new Uint8Array(5), new Uint8Array(cp.IMAGE_SIZE)]) assert.throws(() => b.st.post('/api/restore', x), /not look like|This file is/);
  const odd = cp.edit(old, 3, { mode: 'FM', name: 'BACK', freq: '146' }); odd[cp.csl_addr(5) + 62] = 2; odd.set([1, 0, 0, 0, 2, 0, 0, 0], 0x750);
  a = b.st.post('/api/restore', odd); assert.ok(a.warn && /Not taken over: 100 .*callsign list \(/.test(a.note), a.note);
  assert.deepEqual(b.st.changes().map(x => x.label), ['channel 003 BACK']);
});

test('edits after a write that broke off, retries, second reads', async () => {
  const img = radioImage(), P = (b, p, o) => b.st.post(p, JSON.stringify(o)), start = () => { const b = bench(img, true); b.st.load(img, 'Radio', true); everything(b.st); return b; };
  // nothing was stored, but the editor cannot know: it wants to read first
  let b = start(); b.next = { kind: 'nak', at: 1 }; assert.ok((await b.go('/api/write')).stale);
  const kept = b.names.length; let r = await b.go('/api/write'); assert.ok(r.stale && /Read it again/.test(r.error) && b.names.length === kept);
  r = await b.go('/api/read', { keep: true }); assert.ok(!r.warn && b.st.cut === null && !b.st.unfinished, r.note);
  assert.equal((await b.go('/api/write')).error, ''); assert.ok(b.st.post('/api/restore', img).ok);
  P(b, '/api/revert', {}); await b.go('/api/read', { keep: true }); assert.ok(!b.st.unfinished);
  const one = async at => {
    let c = start(); const want = c.st.img; c.next = { kind: 'cable before', at }; await c.go('/api/write');
    const cut = Uint8Array.from(c.mem), what = `cut before ${at}`;
    // everything undone: the read offers to take back what is there
    P(c, '/api/revert', {}); let j = await c.go('/api/read', { keep: true });
    assert.ok(!j.warn && alike(c.st.img, img), what + j.note + cp.menu(img).filter((m, k) => JSON.stringify(m) !== JSON.stringify(cp.menu(c.st.img)[k])).map(m => m.id)); assert.match(j.note, alike(cut, img) ? /holds nothing/ : /take back/);
    assert.equal(c.st.unfinished, !alike(cut, img), what);
    c.st.load(c.st.base, 'File'); c.mem[0x20] ^= 1; await c.go('/api/read', { keep: true }); assert.equal(c.st.unfinished, !alike(cut, img), what);       // still the same half
    // one entry changed since, one edit undone
    c = start(); c.next = { kind: 'cable before', at }; await c.go('/api/write');
    const i = cp.chain(want, 'csl').at(-1); P(c, '/api/callsign', { i, form: { name: 'typo', call: 'DCS002AL', comment: '' } }); P(c, '/api/revert', { group: 2 });
    const goal = c.st.img; j = await c.go('/api/read', { keep: true }); assert.ok(!j.warn && eq(c.st.img, goal), what + j.note); assert.ok(!/yours replaces/.test(j.note), j.note);
    assert.equal((await c.go('/api/write')).error, ''); assert.ok(eq(c.mem, goal) && !c.st.unfinished, what);
  };
  const total = steps(img, start().st.img).length;
  await Promise.all(Array.from({ length: total }, (_, k) => one(k + 1)));
});

for (const part of [0, 1]) test(`a second write that breaks off as well (${part + 1} of 2)`, async () => {
  const img = radioImage(), start = () => { const b = bench(img, true); b.st.load(img, 'Radio', true); everything(b.st); return b; };
  const total = steps(img, start().st.img).length, one = async (at, again) => {
    const what = `cut before ${at}, then ${again}`, c = start(), want = c.st.img;
    c.next = { kind: 'cable before', at }; await c.go('/api/write'); await c.go('/api/read', { keep: true });
    const half = Uint8Array.from(c.mem); if (steps(half, c.st.img).length < again) return;
    c.next = { kind: 'cable before', at: again }; await c.go('/api/write'); const mem = Uint8Array.from(c.mem), first = c.st.unfinished;
    let j = await c.go('/api/read', { keep: true });
    assert.ok(!j.warn && alike(c.st.img, want), what + j.note); assert.equal(c.st.unfinished, first || !alike(mem, half), what);
    assert.equal((await c.go('/api/write')).error, ''); assert.ok(alike(c.mem, want) && !c.st.unfinished, what);
    // or everything undone after the second: nothing breaks, and the first backup brings all back
    const d = start(); d.next = { kind: 'cable before', at }; await d.go('/api/write'); await d.go('/api/read', { keep: true });
    d.next = { kind: 'cable before', at: again }; await d.go('/api/write'); d.st.post('/api/revert', '{}');
    j = await d.go('/api/read', { keep: true }); assert.equal(j.error, '', what);
    if (d.st.changes().length) assert.equal((await d.go('/api/write')).error, '', what);
    d.st.post('/api/restore', d.kept[0]); if (d.st.changes().length) assert.equal((await d.go('/api/write')).error, '', what);
    assert.ok(alike(d.mem, img), what);
  };
  const pairs = [];
  for (let k = 1; k <= total; k++) for (const m of [1, 2, 3, 5, 9, 17, 33]) if (k % 2 === part) pairs.push([k, m + k % 3]);
  for (let i = 0; i < pairs.length; i += 24) await Promise.all(pairs.slice(i, i + 24).map(p => one(...p)));
});

test('the radio changed a list after a write that broke off', async () => {
  const img = radioImage(), P = (b, p, o) => b.st.post(p, JSON.stringify(o)), calls = x => cp.chain(x, 'csl').map(i => cp.callsign(x, i).call);
  // the list as the radio has it after power-on: what is not linked in is gone
  const radio = mem => { const out = Uint8Array.from(mem); for (const kind of ['csl', 'rpt']) { const o = boot(mem, kind), [addr, n, , , used, free] = cp.KINDS[kind];
    for (let i = 0; i < n; i++) if (!o.includes(i) && used(out.subarray(addr(i), addr(i) + 64))) out.set(free, addr(i)); cp._relink(out, kind, o); } return out; };
  const page = b => { P(b, '/api/callsign', { i: 7, form: { name: 'seven', call: 'REF007AL', comment: '' } });
    P(b, '/api/callsign', { i: null, form: { name: 'x', call: 'DCS001AL', comment: '' } }); P(b, '/api/dlist', { kind: 'csl', op: 'delete', i: 5 }); };
  const start = () => { const b = bench(img, true); b.st.load(img, 'Radio', true); page(b); return b; };
  const ops = { move: x => cp.list_move(cp.list_move(x, 'csl', 2, -1), 'csl', 2, -1), add: x => csl(x, 77),
    rename: x => cp.set_callsign(x, 9, { name: 'theirs', call: 'REF099AL', comment: '' }), delete: x => cp.list_delete(x, 'csl', 10) };
  const want = start().st.img, total = steps(img, want).length; assert.ok(total >= 5);
  for (let at = 1; at <= total; at++) for (const [name, op] of Object.entries(ops)) {
    const b = start(), what = `cut before ${at}, ${name}`; b.next = { kind: 'cable before', at }; await b.go('/api/write');
    b.mem = op(radio(b.mem)); const j = await b.go('/api/read', { keep: true }); cp.check(b.st.img);
    assert.ok(!j.warn && /The callsign list in the page replaces the radio's/.test(j.note), what + j.note);
    // the page's list as a whole; what the radio changed is not merged, but in the list of changes
    assert.ok(!list_differs(b.st.img, want, 'csl'), what);
    const label = b.st.changes().map(x => x.label + x.was + x.kind).join(); assert.match(label, { move: /callsign list/, add: /REF077AL/, rename: /REF009AL|REF099AL/, delete: /REF010AL/ }[name], what);
    assert.equal((await b.go('/api/write')).error, '', what); assert.ok(alike(b.mem, want));
    // the page's edits undone: the list as it was before the write
    const c = start(); c.next = { kind: 'cable before', at }; await c.go('/api/write'); P(c, '/api/revert', {}); c.mem = op(radio(c.mem));
    await c.go('/api/read', { keep: true }); assert.ok(!list_differs(c.st.img, img, 'csl'), what);
  }
});

test('edits that break off, whatever the radio does with what is not linked in', () => {
  const img = cp.set_repeater(radioImage(), null, { ...cp.repeater(radioImage(), 3), freq: '439.4' });                 // with a repeater that is there twice
  // power-on: nothing in the memory changes; the links back are made anew; or what is not linked in is freed as well
  const power = (mem, how) => {
    const out = Uint8Array.from(mem);
    if (how) for (const kind of ['csl', 'rpt']) {
      const o = boot(mem, kind), [addr, n, size, , used, free] = cp.KINDS[kind];
      if (how === 2) for (let i = 0; i < n; i++) if (!o.includes(i) && used(out.subarray(addr(i), addr(i) + size))) out.set(free, addr(i));
      cp._relink(out, kind, o);
    }
    return out;
  };
  for (const kind of ['csl', 'rpt']) for (const [i, d] of [[13, -1], [13, -9], [0, 1], [0, 9], [6, 3], [12, 1]]) {
    const want = cp.list_move(img, kind, i, d);
    for (const mem of states(img, want)) for (const how of [0, 1, 2]) {
      const cur = power(mem, how), undo = carry(want, img, cur, { whole: true }), redo = carry(img, want, undo.img), what = `${kind} ${i} ${d} ${how}`;
      assert.deepEqual([undo.lost, undo.over, redo.lost, redo.over], [[], [], [], []], what);
      assert.deepEqual([cp.chain(undo.img, kind), cp.chain(redo.img, kind)], [cp.chain(img, kind), cp.chain(want, kind)], what);
    }
  }
  // one entry added or deleted, with it in a block of its own or not; then undone, kept, or changed since
  const walked = (x, kind) => { const [addr, , size] = cp.KINDS[kind]; return cp.chain(x, kind).map(i => hex(x.slice(addr(i), addr(i) + size - 4))); };
  for (const e of [0, 1, 8, 12, 14, 15]) for (const kind of ['csl', 'rpt']) for (const what of e ? ['add', 'delete first', 'delete last'] : ['add']) {
    const img = radioImage(e), add = (x, name) => (kind === 'csl' ? csl : rpt)(x, 99, name);
    const want = what === 'add' ? add(img, 'new') : cp.list_delete(img, kind, what === 'delete last' ? e - 1 : 0);
    const goals = what === 'add' ? [img, want, add(img, 'renamed')] : [img, want];
    for (const mem of states(img, want)) for (const how of [0, 1, 2]) for (const goal of goals) {
      const undo = carry(want, img, power(mem, how), { whole: true }), c = carry(img, goal, undo.img), t = `${kind} ${e} ${what} ${how}`;
      assert.deepEqual([undo.lost, undo.over, c.lost, c.over], [[], [], [], []], t); cp.check(c.img);
      assert.deepEqual(walked(c.img, kind), walked(goal, kind), t);
    }
  }
});

test('an entry added in the middle stays there, and a copy is added', () => {
  // the entry before it is gone there: behind the next one before that, here the start
  const four = radioImage(4); let x = cp.set_callsign(cp.list_move(four, 'csl', 1, -1), null, { name: 'x', call: 'DCS001AL', comment: '' });
  for (let k = 0; k < 3; k++) x = cp.list_move(x, 'csl', 4, -1);
  assert.deepEqual(cp.chain(x, 'csl'), [1, 4, 0, 2, 3]); const y = carry(four, x, cp.list_delete(four, 'csl', 1)); cp.check(y.img);
  assert.deepEqual(cp.chain(y.img, 'csl').map(i => cp.callsign(y.img, i).call), ['DCS001AL', 'REF000AL', 'REF002AL', 'REF003AL']); assert.deepEqual(y.lost, []);
  // a new entry takes the place in the memory of one that is gone there: it does not take its place in the order
  const three = radioImage(3), n = (x, c) => cp.set_callsign(x, null, { name: 'n', call: c, comment: '' });
  let z = n(n(three, 'XRF001AL'), 'XRF002AL'); for (let k = 0; k < 3; k++) z = cp.list_move(z, 'csl', 3, -1); z = cp.list_move(z, 'csl', 4, -1);
  const w = carry(three, z, cp.list_delete(n(three, 'XRF003AL'), 'csl', 1)); cp.check(w.img);
  assert.deepEqual(cp.chain(w.img, 'csl').map(i => cp.callsign(w.img, i).call), ['XRF001AL', 'REF000AL', 'XRF002AL', 'REF002AL', 'XRF003AL']);
  // two entries that changed places in the radio's memory: the page's new order is not taken for done
  const swapped = Uint8Array.from(three), q = [0, 1].map(i => three.slice(cp.csl_addr(i), cp.csl_addr(i) + 60)); swapped.set(q[1], cp.csl_addr(0)); swapped.set(q[0], cp.csl_addr(1));
  cp._relink(swapped, 'csl', [1, 0, 2]); assert.deepEqual(carry(three, cp.list_move(three, 'csl', 1, -1), swapped).lost, ['callsign list: the new order']);
  const img = radioImage(), theirs = cp.set_repeater(cp.set_callsign(img, 9, { name: 'theirs', call: 'REF099AL', comment: '' }), 9, { ...cp.repeater(img, 9), freq: '439.4', name: 'theirs' });
  const added = cp.set_callsign(img, null, { name: 'x', call: 'DCS001AL', comment: '' }), mine = cp.list_move(added, 'csl', 14, -6);
  let c = carry(img, mine, theirs); assert.deepEqual(c.lost, []); assert.deepEqual(cp.chain(c.img, 'csl'), cp.chain(mine, 'csl'));
  c = carry(img, cp.set_repeater(img, null, { ...cp.repeater(img, 3), freq: '439.4' }), theirs); assert.deepEqual(c.lost, []); assert.equal(cp.chain(c.img, 'rpt').length, 15);
});

test('a list that was broken before a write that broke off', async () => {
  const good = radioImage(), bad = Uint8Array.from(good); bad[cp.csl_addr(5) + 62] = 2; bad[cp.csl_addr(5) + 63] = 0;
  const total = steps(bad, good).length; assert.ok(total > 3);
  for (let at = 1; at <= total; at++) {
    const b = bench(bad, true); b.st.load(bad, 'Radio', true); b.st.post('/api/restore', good);
    b.next = { kind: 'cable before', at }; await b.go('/api/write'); b.st.post('/api/revert', '{}');
    const cut = Uint8Array.from(b.mem), j = await b.go('/api/read', { keep: true });
    assert.equal(b.st.unfinished, !eq(cut, bad), String(at));
    if (at === 1) { assert.match(j.note, /holds nothing of the write.*Restore a backup to repair/); continue; }
    if (list_differs(cut, bad, 'csl')) assert.match(j.note, /There is nothing to write\. Not taken over: callsign list \(it was broken.*Restore a backup/);
    b.st.post('/api/restore', good); assert.equal((await b.go('/api/write')).error, ''); assert.ok(alike(b.mem, good));
  }
});

test('the interval of 654 is named only when it is missing', async () => {
  const img = cp.set_menu(radioImage(), '654', 1); cp._put_pair(img, 0x1780, cp.pair(img, 0x1780) | 3 << 6);
  assert.equal(cp.menu_value(img, cp.MENU_BY_ID.get('654')), 1);
  const go = async undo => { const b = bench(img, true); b.st.load(img, 'Radio', true); b.st.post('/api/setting', '{"id": "654", "value": 0}');
    b.next = { kind: 'cable after', at: 1 }; await b.go('/api/write'); if (undo) b.st.post('/api/revert', '{}'); return [b, await b.go('/api/read', { keep: true })]; };
  let [b, j] = await go(false); assert.ok(!j.warn && /already holds all/.test(j.note) && !b.st.unfinished, j.note);
  [b, j] = await go(true); assert.match(j.note, /654 Position TX: its interval/);
  b = bench(radioImage(), true); b.st.load(radioImage(), 'Radio', true); assert.match(b.st.post('/api/restore', img).note, /654 Position TX: its interval/);
});

test('callsigns twice, a damaged list, odd channels', () => {
  const img = radioImage(), call = (x, i, c, name = 'n') => cp.set_callsign(x, i, { name, call: c, comment: '' });
  let c = carry(img, call(img, 7, 'XRF001AL'), csl(call(img, 9, 'XRF001AL'), 88)); cp.check(c.img); assert.deepEqual(c.lost, ['change callsign list XRF001AL n']);
  c = carry(img, call(img, null, 'XRF001AL'), call(img, 9, 'XRF001AL', 'other')); cp.check(c.img); assert.deepEqual(c.lost, ['add callsign list XRF001AL n']);
  const twice = Uint8Array.from(img); twice.set(img.subarray(cp.csl_addr(3) + 16, cp.csl_addr(3) + 24), cp.csl_addr(4) + 16);
  assert.match(carry(img, twice, img, { check: true }).lost[0], /callsign twice/);
  const hurt = csl(img, 90); hurt[cp.csl_addr(5) + 62] = 2; hurt[cp.csl_addr(5) + 63] = 0;
  assert.match(carry(img, call(img, 7, 'XRF001AL'), hurt).lost[0], /all changes \(the radio's list is damaged\)/);
  const o = cp.RECORDS + 40, name = cp.parts(1).map(x => x[0]).find(p => p !== o && p !== cp.FLAGS + 4);
  for (const [what, p, v] of [['name', name, 0xE4], ['step', o + 8, 0xF0], ['split', o + 10, 4]]) {      // split: transmits on the offset, 0 Hz or none
    const odd = Uint8Array.from(img); odd[p] = v;
    assert.deepEqual(carry(img, odd, img, { check: true }).lost, ['channel 001'], what);
  }
  const m = cp.MENU_BY_ID.get('401'), [p] = cp.menu_ranges(m)[0], raw = Uint8Array.from(img); raw[p] = 126;             // the radio's own odd value
  assert.equal(carry(cp.set_menu(raw, '401', 1), raw, cp.set_menu(raw, '401', 1)).img[p], 126);
});

test('a renamed callsign is not there twice', () => {
  const chained = cp.set_callsign(cp.set_callsign(radioImage(), 5, { name: 'a', call: 'XLX999AL', comment: '' }), 0, { name: 'b', call: 'REF005AL', comment: '' });
  for (const mem of states(radioImage(), chained)) { const c = boot(mem, 'csl').map(i => cp.callsign(mem, i).call); assert.equal(new Set(c).size, c.length); }
  const img = radioImage(), want = cp.set_callsign(cp.set_callsign(img, 3, { name: 'was 3', call: 'XLX999AL', comment: '' }), null, { name: 'new', call: 'REF003AL', comment: '' });
  for (const mem of states(img, want)) { const c = boot(mem, 'csl').map(i => cp.callsign(mem, i).call); assert.equal(new Set(c).size, c.length); }
});

test('restore takes nothing the radio could not have, and nothing unseen', async () => {
  const img = radioImage(), b = bench(img); b.st.load(img, 'Radio', true);
  const bad = Uint8Array.from(img), le = (a, v) => { for (let k = 0; k < 4; k++) bad[a + k] = v >>> 8 * k & 255; };
  le(cp.RECORDS + 40, 1234567890); bad[cp.FLAGS + 4 * 2 + 2] = 99;                    // channel 1: frequency, channel 2: group
  le(0x4CD00, 1515870810); bad[0x2B0] = 0x77; bad.set([65, 0, 66], 0x100);            // FM memory, MY selector, bytes behind a text's end
  bad[cp.GROUP_NAMES] = 0x07; bad[0x4A000] = 0x07; le(cp.rpt_addr(2) + 0x30, 1500000000);
  const a = b.st.post('/api/restore', bad); assert.ok(a.warn);
  for (const x of ['channel 001', 'channel 002', 'FM radio memories 0 MHz', 'group 0', 'repeater continent 0', 'repeater list']) assert.ok(a.note.includes(x), `${x}: ${a.note}`);
  assert.deepEqual(b.st.changes().map(x => x.label), ['DTMF memories 0: A']);
  const c = bench(img); c.st.load(img, 'Radio', true); const same = Uint8Array.from(img); same.set([0, 65, 66], 0x100);
  assert.match(c.st.post('/api/restore', same).note, /already holds everything/); assert.ok(eq(c.st.img, img));
});

test('restore any damaged radio data without touching the rest', () => {
  const old = radioImage(), r = rng(21);
  for (let k = 0; k < 60; k++) {
    const cur = Uint8Array.from(old);
    for (let j = 0; j < 40; j++) cur[r(2) ? r(0x2000) : cp.CSL + r(0x4B00)] = r(256);
    const c = carry(cur, old, cur);
    for (const [a, d] of steps(cur, c.img)) for (let j = 0; j < 256; j++) if (!cp.area(a + j)) assert.equal(d[j], cur[a + j]);
    assert.deepEqual(cp.menu(c.img).filter((x, k) => JSON.stringify(x) !== JSON.stringify(cp.menu(old)[k])).filter(x => !c.lost.some(l => l.startsWith(cp.MENU_BY_ID.get(x.id).menu + ' '))), []);
    assert.ok(!list_differs(c.img, old, 'csl') && eq(carry(cur, c.img, cur).img, c.img));
  }
});
