// Getting changes from one codeplug onto another: the order in which they go to the radio, so that it can lose the
// connection after any block (steps), and the edits themselves (carry: read again and keep them, or restore a backup).
import * as cp from './codeplug.js';
import { CodeplugError } from './codeplug.js';

const u16 = (b, a) => b[a] | b[a + 1] << 8;
const put = (out, src, a, n) => out.set(src.subarray(a, a + n), a);
const blockOf = a => a - a % 256;
const LIST_NAME = { rpt: 'repeater list', csl: 'callsign list' };
/** the 256-byte blocks a D-STAR list lives in, its head and tail included */
export function list_blocks(kind) {
  const [addr, n, , ht] = cp.KINDS[kind], out = new Set([blockOf(ht)]);
  for (let i = 0; i < n; i++) out.add(blockOf(addr(i)));
  return [...out].sort((a, b) => a - b);
}
/** kind's entries, head and tail, from one codeplug to another */
export function list_copy(to, from, kind) {
  const [addr, n, size, ht] = cp.KINDS[kind];
  put(to, from, ht, 4);
  for (let i = 0; i < n; i++) put(to, from, addr(i), size);
}

/** whether kind's entries, or its head and tail, differ */
export function list_differs(a, b, kind) {
  const [addr, n, size, ht] = cp.KINDS[kind];
  if (!cp.sameBytes(a, b, ht, ht, 4)) return true;
  for (let i = 0; i < n; i++) if (!cp.sameBytes(a, b, addr(i), addr(i), size)) return true;
  return false;
}

/** a list as the radio builds it at power-on (0xC0084882 repeaters, 0xC0082F68 callsigns): from the head along the next
 * links to 0xFFFF. It looks at neither the tail, nor the previous links, nor entries that are not linked in. null: a
 * link out of range or a loop, for which it shows no repeaters, or erases all callsigns. */
export function walk(img, kind) {
  const [addr, n, size, ht] = cp.KINDS[kind], order = [], seen = new Set();
  for (let i = u16(img, ht); i !== 0xFFFF; i = u16(img, addr(i) + size - 2)) {
    if (i >= n || seen.has(i)) return null;
    seen.add(i); order.push(i);
  }
  return order;
}

/** the entries of goal that can stay where they are: the longest run of them that chain has in the same order */
function staying(chain, goal) {
  const at = new Map(goal.map((x, k) => [x, k])), a = chain.filter(x => at.has(x)).map(x => at.get(x));
  const len = [], from = [];
  let best = -1;
  a.forEach((v, k) => {
    len[k] = 1; from[k] = -1;
    for (let m = 0; m < k; m++) if (a[m] < v && len[m] >= len[k]) { len[k] = len[m] + 1; from[k] = m; }
    if (best < 0 || len[k] > len[best]) best = k;
  });
  const out = new Set();
  for (let k = best; k >= 0; k = from[k]) out.add(goal[a[k]]);
  return out;
}

/** the block writes that turn held into want, as [address, bytes]. After each of them the radio may stop: it then holds
 * no deleted channel that is still in use, and two lists that it can walk to the end, with every entry that both have
 * but the one just being moved.
 *
 * In a list, first the links pass over the removed entries, then the entries that remain get their new data (so that no
 * callsign is there twice unless entries swap theirs). Then each new or moved entry is taken out of the walk,
 * written with its link to the next one, and only then linked in behind its new neighbour. What the walk does not look
 * at comes last: the previous links, the tail, the bytes of removed entries. A block holds three or four entries and
 * is written again when a later step needs another one of them. */
export function steps(held, want) {
  const work = Uint8Array.from(held), out = [];
  const send = a => {
    const b = blockOf(a), last = out.at(-1), data = work.slice(b, b + 256);
    if (last && last[0] === b) last[1] = data;                    // the block just written: one write does both
    else out.push([b, data]);
  };
  const set = (a, n) => { if (!cp.sameBytes(work, want, a, a, n)) { put(work, want, a, n); send(a); } };

  for (let n = 0; n < cp.ALL; n++) {
    const f = cp.FLAGS + 4 * n;
    if (work[f] !== 0xFF && want[f] === 0xFF) set(f, 4);
  }
  const lists = new Set(Object.keys(cp.KINDS).flatMap(list_blocks));
  for (const a of cp.blocks(work, want)) if (!lists.has(a)) set(a, 256);
  for (const [kind, [addr, n, size, ht]] of Object.entries(cp.KINDS)) {
    if (!list_differs(work, want, kind)) continue;
    const goal = walk(want, kind);
    if (!goal) throw new CodeplugError(`The ${LIST_NAME[kind]} links are broken.`);
    let chain = walk(work, kind);
    if (!chain) { work.fill(0xFF, ht, ht + 4); send(ht); chain = []; }      // broken on the radio: empty while it is mended
    /** entry i (undefined: the head) linked to entry to (undefined: the end) */
    const link = (i, to = 0xFFFF) => {
      const p = i === undefined ? ht : addr(i) + size - 2;
      work[p] = to & 255; work[p + 1] = to >> 8;
      send(p);
    };
    const wanted = new Set(goal), next = i => u16(work, i === undefined ? ht : addr(i) + size - 2);
    chain = chain.filter(i => wanted.has(i));
    for (let k = -1; k < chain.length; k++) if (next(chain[k]) !== (chain[k + 1] ?? 0xFFFF)) link(chain[k], chain[k + 1]);
    const call = (x, i) => kind === 'csl' ? cp.text(x.subarray(addr(i) + 16, addr(i) + 24)).trimEnd() : i;
    for (let left = chain.filter(i => !cp.sameBytes(work, want, addr(i), addr(i), size - 4)); left.length;) {
      const held = new Map(left.map(i => [call(work, i), i]));               // first one whose new callsign no other still has
      const i = left.find(j => (held.get(call(want, j)) ?? j) === j) ?? left[0];
      set(addr(i), size - 4); left = left.filter(j => j !== i);
    }
    const stay = staying(chain, goal);
    goal.forEach((i, g) => {
      if (stay.has(i)) return;
      const k = chain.indexOf(i);
      if (k >= 0) { link(chain[k - 1], chain[k + 1]); chain.splice(k, 1); }
      const p = g ? chain.indexOf(goal[g - 1]) : -1;
      put(work, want, addr(i), size - 4); link(i, chain[p + 1]); link(chain[p], i);
      chain.splice(p + 1, 0, i);
    });
    for (let i = 0; i < n; i++) set(addr(i), size);
    set(ht, 4);
  }
  for (const a of cp.blocks(work, want)) set(a, 256);
  return out;
}

// 654 Position TX: an interval (1-5) makes the radio transmit by itself; the page does not show it, so it is not carried
const interval = x => { const v = (cp.pair(x, 0x1780) || 0) >>> 6 & 7; return v <= 5 ? v : 0; };

/** a channel in use that the editor itself could have made, as far as the radio may transmit or stumble over it */
function sound(img, n) {
  const c = cp.channel(img, n), ok = f => f >= 100_000 && f <= 524_000_000 && f % 10 === 0, f = cp.FLAGS + 4 * n;
  return !c || (ok(c.freq) && ok(c.tx) && (n >= cp.CHANNELS || img[f + 2] < cp.GROUPS) && c.step !== '?' && /^[ -~]*$/.test(c.name));
}

/** the edits that led from base to mine, put on top of cur. Returns {img, over, lost, unsure}: over names what cur had changed
 * too (the edit replaces it), lost what could not be carried over. cut: {base, img} of a write that broke off before cur was
 * read, and base and mine are its two ends. check: mine is a file from elsewhere, so its data must keep the editor's rules (restore: carry(radio,
 * backup, radio)); what only differs in bytes nobody sees stays as it is.
 * Only what the editor can edit is touched: never calibration, factory data, pairings, logs, or bits of a setting's
 * bytes that are not the setting's. */
export function carry(base, mine, cur, { cut = null, check = false } = {}) {
  const over = [], lost = [], unsure = [];
  let img = Uint8Array.from(cur);
  const same = (a, b, ranges) => ranges.every(([p, k]) => cp.sameBytes(a, b, p, p, k));
  const bytes = (ranges, label) => {
    if (same(base, mine, ranges)) return;
    if (ranges.some(r => !same(cur, base, [r]) && !same(cur, mine, [r]))) over.push(label);       // (part by part: a write may have been cut off)
    for (const [p, k] of ranges) put(img, mine, p, k);
  };
  /** check: get(img) through set(img, value), which throws for a value the radio does not have */
  const value = (label, get, set) => {
    const w = get(mine);
    if (w === get(img)) return;
    try {
      const next = set(img, w);
      if (get(next) !== w) throw new CodeplugError('not the same');
      img = next;
    } catch (e) { if (!(e instanceof CodeplugError || e instanceof TypeError)) throw e; lost.push(label); }
  };

  const unused = (x, n) => x[cp.FLAGS + 4 * n] === 0xFF;          // whatever its record and name still hold
  for (const n of cp.changed(base, mine)) {
    if (unused(base, n) && unused(mine, n)) continue;
    if (check && !sound(mine, n)) lost.push(`channel ${cp.label(n)}`);
    else bytes(cp.parts(n), `channel ${cp.label(n)}`);
  }
  for (let g = 0; g < cp.GROUPS; g++) {
    if (check) value(`group ${g}`, x => cp.group_name(x, g) || `GRP-${g}`, (x, v) => cp.set_group(x, g, v));
    else bytes([[cp.GROUP_NAMES + 16 * g, 16]], `group ${g}`);
  }
  for (const [sec, d] of Object.entries(cp.LISTS)) {
    for (let i = 0; i < d.count; i++) {
      for (const f of d.fields) {
        const r = [[f.addr(i), f.size + (f.kind === 'fm' ? 1 : 0)]], label = `${d.title} ${d.row(i)} ${f.label}`;
        if (!same(base, mine, r) && [mine, cur].some(x => cp.list_locked(x, sec, i, f.key))) lost.push(label);
        else if (check) value(label, x => cp.list_value(x, sec, i, f), (x, v) => cp.set_list(x, sec, i, f.key, v));
        else bytes(r, label);
      }
    }
    if (!d.pick) continue;
    const label = `${d.title}: in use`;
    if (check) value(label, x => cp.lists(x)[sec].pick, (x, v) => cp.set_list(x, sec, null, 'pick', v));
    else bytes([[d.pick[0], 1]], label);
  }
  for (const m of cp.MENU) {
    const [b, w, c] = [base, mine, cur].map(x => JSON.stringify(cp.menu_value(x, m))), label = `${m.menu} ${m.label}`;
    if (m.id === '654' && w === '1' && interval(mine) && interval(mine) !== interval(cur) && interval(mine) !== interval(base))
      lost.push(`${label}: its interval, which is only set in the radio`);
    if (b === w || c === w) continue;
    let next = null;
    try { next = cp.set_menu(img, m.id, JSON.parse(w)); } catch { /* a value the radio's own menu does not have */ }
    if (!next && !check && m.type !== 'od74') {                   // the radio's own data, however odd
      next = Uint8Array.from(img);
      for (const [p, q] of cp.menu_ranges(m)) put(next, mine, p, q - p);
    }
    if (!next || JSON.stringify(cp.menu_value(next, m)) !== w) { lost.push(`${label} (${cp.menu_text(mine, m)})`); continue; }
    if (c !== b) over.push(label);
    img = next;
  }
  for (const [kind, [a, n]] of Object.entries(cp.RPT_NAMES)) {
    for (let j = 0; j < n; j++) {
      const p = a + 16 * j, label = `repeater ${kind} ${j}`;
      if (!check) { bytes([[p, 16]], label); continue; }
      value(label, x => cp.text(x.subarray(p, p + 16)), (x, v) => {
        const o = Uint8Array.from(x), s = cp._str(v, 'Name', 16, 'latin');
        o.fill(0, p, p + 16); o.set(Uint8Array.from(s, c => c.charCodeAt(0)), p);
        return o;
      });
    }
  }
  for (const kind of Object.keys(cp.KINDS)) img = carry_list(base, mine, cur, img, kind, lost, over, unsure, cut, check);
  return { img, over, lost, unsure };
}

/** whether the radio shows the same list for both: the same entries in the same order. What it does in its memory with
 * entries that are not linked in, and with the links back, does not count. */
function same_walk(a, b, kind) {
  const [addr, n, size, ht] = cp.KINDS[kind];
  let i = u16(a, ht), j = u16(b, ht);
  for (let k = 0; k <= n; k++) {
    if (i !== j) return false;
    if (i >= n) return true;
    if (!cp.sameBytes(a, b, addr(i), addr(i), size - 4)) return false;
    i = u16(a, addr(i) + size - 2); j = u16(b, addr(j) + size - 2);
  }
  return true;                                                  // the same loop
}

/** where the write from cut.base to cut.img stopped, as cur's list kind has it: [the list then, sure]. sure: cur has just
 * that list. Otherwise it was changed on the radio since, and this is the state it is closest to. */
function stopped(cut, cur, kind) {
  const [addr, n, size, ht] = cp.KINDS[kind], work = Uint8Array.from(cut.base), all = steps(cut.base, cut.img);
  if (same_walk(work, cur, kind)) return [work, true];
  // counted in entries and links, not bytes: a changed name says as much as a new entry
  const differ = (a, k) => cp.sameBytes(work, cur, a, a, k) ? 0 : 1;
  const off = i => i < 0 ? differ(ht, 2) + differ(ht + 2, 2) : differ(addr(i), size - 4) + differ(addr(i) + size - 4, 2) + differ(addr(i) + size - 2, 2);
  const far = Array.from({ length: n + 1 }, (_, i) => off(i - 1));                // [0]: head and tail
  const there = new Map([[blockOf(ht), [-1]]]);                                    // the entries in each block
  for (let i = 0; i < n; i++) { const b = blockOf(addr(i)); if (there.has(b)) there.get(b).push(i); else there.set(b, [i]); }
  const old = new Map();                                        // block: what it has held so far
  let sum = far.reduce((a, b) => a + b, 0), best = sum, at = 0;
  for (const [k, [b, d]] of all.entries()) {
    const seen = old.get(b) || [work.slice(b, b + 256)], now = cur.subarray(b, b + 256);
    const proof = cp.sameBytes(now, d, 0, 0, 256) && !seen.some(x => cp.sameBytes(now, x, 0, 0, 256));     // this block was stored, so all before it were
    old.set(b, [...seen, d]); work.set(d, b);
    if (there.has(b) && same_walk(work, cur, kind)) return [work, true];
    for (const i of there.get(b) || []) { const o = off(i); sum += o - far[i + 1]; far[i + 1] = o; }
    if (proof || sum < best) { best = sum; at = k + 1; }
  }
  const out = Uint8Array.from(cut.base);
  for (const [b, d] of all.slice(0, at)) out.set(d, b);
  return [out, false];
}

/** one D-STAR list for carry(); img: cur with the edits so far */
function carry_list(base, mine, cur, img, kind, lost, over, unsure, cut, check) {
  const [addr, n, size, ht, used, free] = cp.KINDS[kind], name = LIST_NAME[kind], key = kind === 'csl' ? 16 : 32;
  if (!list_differs(base, mine, kind)) return img;
  const body = size - 4;                                        // an entry without its links
  const at = (x, i) => x.subarray(addr(i), addr(i) + size);
  const label = (x, i) => { const r = at(x, i); return `${name} ${cp.text(r.subarray(key, key + 8)).trim()} ${cp.text(r.subarray(0, 16)).trim()}`.trimEnd(); };
  const call = (x, i) => cp.text(at(x, i).subarray(16, 24)).trimEnd();
  const same = (a, i, b, j) => cp.sameBytes(a, b, addr(i), addr(j), body);
  const out = Uint8Array.from(img);
  const damaged = (() => { try { cp.chain(cur, kind); return false; } catch (e) { if (e instanceof CodeplugError) return true; throw e; } })();
  // Where the write broke off is known from the radio's list. If the radio walks it the same way, nobody else changed it
  let untouched = false;
  if (cut) {
    [base, untouched] = stopped(cut, cur, kind);                // what differs from it was changed on the radio
    if (!untouched) unsure.push(name);
    if (!damaged && (!list_differs(base, mine, kind) || (untouched && same_walk(cur, mine, kind)))) return img;
  }
  // The radio still holds the list as it was read, or as a write of these edits left it (every entry is an old or a new
  // one, and the links do not fit together): all of mine
  let whole = !list_differs(cur, base, kind) || !list_differs(cur, mine, kind) || (damaged && !(cut && walk(cur, kind))) || untouched;
  for (let i = 0; whole && !untouched && i < n; i++) whole = [base, mine, ...cut ? [cut.base, cut.img] : []].some(x => cp.sameBytes(cur, x, addr(i), addr(i), body));

  let goal;
  try {
    goal = cp.chain(mine, kind);
    if (kind === 'csl' && new Set(goal.map(i => call(mine, i))).size !== goal.length) throw new CodeplugError('It has a callsign twice.');
    const far = check && kind === 'rpt' && goal.find(i => !same(base, i, mine, i) && cp.repeater(mine, i).freq >= 1_300_000_000);
    if (far || far === 0) throw new CodeplugError(`The frequency of entry ${far} is out of range.`);
  } catch (e) {
    if (!(e instanceof CodeplugError)) throw e;
    if (!(cut && whole)) { lost.push(`${name} (${e.message})`); return img; }        // (back to a list that was broken before: see read())
  }
  if (whole) {
    if (cut && !untouched) over.push(name);
    list_copy(out, mine, kind);
    return out;
  }

  // Someone edited the list on the radio meanwhile: entry by entry
  let order = damaged ? cut && walk(cur, kind) : cp.chain(cur, kind);
  if (!order) { lost.push(`${name}: all changes (the radio's list is damaged)`); return img; }
  const adrift = new Set();                                     // entries that write had taken out or not linked in yet: nobody deleted them
  if (damaged) {
    order = order.filter(i => used(at(cur, i)));
    for (let i = 0; i < n; i++) if (!order.includes(i) && used(at(cur, i))) { out.set(free, addr(i)); adrift.add(i); }
  }
  const was = (walk(base, kind) || []).filter(i => used(at(base, i)) && !adrift.has(i));
  const taken = (i, c) => kind === 'csl' && order.some(j => j !== i && call(out, j) === c);
  const old = new Set(was), now = new Set(goal);
  // where entry i is now: the radio may have put another one in its place, and it in another
  const there = order, place = i => same(cur, i, base, i) ? i : there.find(j => !(old.has(j) && same(cur, j, base, j)) && same(cur, j, base, i)) ?? i;
  for (const i of was) {
    if (now.has(i)) continue;
    const p = place(i);
    if (!order.includes(p)) continue;                           // deleted there too
    if (cut && !used(at(cut.base, i)) && !same(cur, p, base, i)) continue;      // not the one that write added
    if (!same(cur, p, base, i)) { lost.push(`delete ${label(base, i)}`); continue; }
    out.set(free, addr(p)); order = order.filter(j => j !== p);
  }
  for (const i of goal) {
    if (!old.has(i) || same(base, i, mine, i)) continue;
    const p = place(i);
    if (!order.includes(p) || !(same(cur, p, base, i) || same(cur, p, mine, i)) || taken(p, call(mine, i))) { lost.push(`change ${label(mine, i)}`); continue; }
    out.set(at(mine, i).subarray(0, body), addr(p));
  }
  const theirs = new Set(was.map(place)), last = goal.findLastIndex(i => old.has(i)), put_at = new Map(was.map(i => [i, place(i)]));
  for (const [g, i] of goal.entries()) {
    if (old.has(i)) continue;
    const twin = order.find(j => !theirs.has(j) && same(out, j, mine, i));
    if (twin !== undefined) { theirs.add(twin); put_at.set(i, twin); continue; }       // added there too
    let j = order.includes(i) ? 0 : i;
    while (j < n && order.includes(j)) j++;
    if (j >= n || taken(-1, call(mine, i))) { lost.push(`add ${label(mine, i)}`); continue; }
    out.set(at(mine, i), addr(j)); theirs.add(j); put_at.set(i, j);
    // behind the entry it follows here; at the end if it is among the last here
    const p = g ? order.indexOf(put_at.get(goal[g - 1])) : -1;
    if (g > last || (g && p < 0)) order.push(j); else order.splice(p + 1, 0, j);
  }
  const kept = a => a.filter(i => old.has(i) && now.has(i)).join();
  const here = goal.filter(i => old.has(i)).map(place).filter(i => order.includes(i)), among = new Set(here);
  if (kept(was) !== kept(goal) && here.join() !== order.filter(i => among.has(i)).join()) lost.push(`${name}: the new order`);
  cp._relink(out, kind, order);
  return out;
}

/** the backup was made from another radio: the serial numbers (0x4FFE0, CAT command AE) differ */
export function other_radio(a, b) { return !cp.sameBytes(a, b, 0x4FFE0, 0x4FFE0, 16); }
