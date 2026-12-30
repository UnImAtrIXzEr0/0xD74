// Getting changes from one codeplug onto another: the order in which they go to the radio, so that it can lose the
// connection after any block (steps), and the edits themselves (carry: read again and keep them, or restore a backup).
import * as cp from './codeplug.js';
import { CodeplugError } from './codeplug.js';

const u16 = (b, a) => b[a] | b[a + 1] << 8;
const put = (out, src, a, n) => out.set(src.subarray(a, a + n), a);
const blockOf = a => a - a % 256;
export const LIST_NAME = { rpt: 'repeater list', csl: 'callsign list' };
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

/** the edits that led from base to mine, put on top of cur. Returns {img, over, lost}: over names what cur had changed
 * too (the edit replaces it), lost what could not be carried over. whole: the D-STAR lists that
 * differ are not merged, mine replaces cur's (after a write that broke off, cur's are half written).
 * check: mine is a file from elsewhere, so its data must keep the editor's rules (restore: carry(radio,
 * backup, radio)); what only differs in bytes nobody sees stays as it is.
 * Only what the editor can edit is touched: never calibration, factory data, pairings, logs, or bits of a setting's
 * bytes that are not the setting's. */
export function carry(base, mine, cur, { whole = false, check = false } = {}) {
  const over = [], lost = [];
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
  for (const kind of Object.keys(cp.KINDS)) {
    if (!list_differs(base, mine, kind)) continue;
    if (whole) list_copy(img, mine, kind); else img = carry_list(base, mine, cur, img, kind, lost, check);
  }
  return { img, over, lost };
}

/** one D-STAR list for carry(); img: cur with the edits so far */
function carry_list(base, mine, cur, img, kind, lost, check) {
  const [addr, n, size, ht, used, free] = cp.KINDS[kind], name = LIST_NAME[kind], key = kind === 'csl' ? 16 : 32;
  const body = size - 4;                                        // an entry without its links
  const at = (x, i) => x.subarray(addr(i), addr(i) + size);
  const label = (x, i) => { const r = at(x, i); return `${name} ${cp.text(r.subarray(key, key + 8)).trim()} ${cp.text(r.subarray(0, 16)).trim()}`.trimEnd(); };
  const call = (x, i) => cp.text(at(x, i).subarray(16, 24)).trimEnd();
  const same = (a, i, b, j) => cp.sameBytes(a, b, addr(i), addr(j), body);
  const out = Uint8Array.from(img);
  let goal;
  try {
    goal = cp.chain(mine, kind);
    if (kind === 'csl' && new Set(goal.map(i => call(mine, i))).size !== goal.length) throw new CodeplugError('It has a callsign twice.');
    const far = check && kind === 'rpt' && goal.find(i => !same(base, i, mine, i) && cp.repeater(mine, i).freq >= 1_300_000_000);
    if (far || far === 0) throw new CodeplugError(`The frequency of entry ${far} is out of range.`);
  } catch (e) {
    if (!(e instanceof CodeplugError)) throw e;
    lost.push(`${name} (${e.message})`); return img;
  }
  if (!list_differs(cur, base, kind) || !list_differs(cur, mine, kind)) { list_copy(out, mine, kind); return out; }

  // Someone edited the list on the radio meanwhile: entry by entry
  let order;
  try { order = cp.chain(cur, kind); } catch (e) {
    if (!(e instanceof CodeplugError)) throw e;
    lost.push(`${name}: all changes (the radio's list is damaged)`); return img;
  }
  const was = (walk(base, kind) || []).filter(i => used(at(base, i)));
  const taken = (i, c) => kind === 'csl' && order.some(j => j !== i && call(out, j) === c);
  const old = new Set(was), now = new Set(goal);
  for (const i of was) {
    if (now.has(i)) continue;
    if (!order.includes(i)) continue;                           // deleted there too
    if (!same(cur, i, base, i)) { lost.push(`delete ${label(base, i)}`); continue; }
    out.set(free, addr(i)); order = order.filter(j => j !== i);
  }
  for (const i of goal) {
    if (!old.has(i) || same(base, i, mine, i)) continue;
    if (!order.includes(i) || !(same(cur, i, base, i) || same(cur, i, mine, i)) || taken(i, call(mine, i))) { lost.push(`change ${label(mine, i)}`); continue; }
    put(out, mine, addr(i), body);
  }
  const place = new Map(was.filter(i => order.includes(i)).map(i => [i, i])), theirs = new Set(place.keys()), last = goal.findLastIndex(i => old.has(i));     // the entries here: where they are there
  for (const [g, i] of goal.entries()) {
    if (old.has(i)) continue;
    const twin = order.find(j => !theirs.has(j) && same(out, j, mine, i));
    if (twin !== undefined) { place.set(i, twin); theirs.add(twin); continue; }       // added there too
    let j = order.includes(i) ? 0 : i;
    while (j < n && order.includes(j)) j++;
    if (j >= n || taken(-1, call(mine, i))) { lost.push(`add ${label(mine, i)}`); continue; }
    out.set(at(mine, i), addr(j)); place.set(i, j); theirs.add(j);
    // behind the nearest entry before it here that is still there; at the end if it is among the last here
    let p = -1;
    for (let q = g - 1; q >= 0 && p < 0; q--) p = order.indexOf(place.get(goal[q]));
    if (g > last) order.push(j); else order.splice(p + 1, 0, j);
  }
  const kept = a => a.filter(i => old.has(i) && now.has(i)).join();
  const here = goal.filter(i => old.has(i) && place.has(i)), among = new Set(here);
  if (kept(was) !== kept(goal) && (here.join() !== order.filter(i => among.has(i)).join() || !here.every(i => same(out, i, mine, i)))) lost.push(`${name}: the new order`);
  cp._relink(out, kind, order);
  return out;
}

/** the backup was made from another radio: the serial numbers (0x4FFE0, CAT command AE) differ */
export function other_radio(a, b) { return !cp.sameBytes(a, b, 0x4FFE0, 0x4FFE0, 16); }
