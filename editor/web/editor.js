// The editor's state: a port of State and write_channels of the former editor/editor.py, for the browser. The page talks to it
// through request(), which answers the same /api/... paths the Python server did.
import * as cp from './codeplug.js';
import { CodeplugError } from './codeplug.js';
import { Programming, Radio, RadioError, SerialLink, Stale, USB_FILTER } from './radio.js';
import { carry, list_blocks, list_copy, list_differs, LIST_NAME, other_radio, steps, walk } from './transfer.js';

export const MIRROR = 0xC0C00000;
export const BLOCK = 100;

const known = e => e instanceof CodeplugError || e instanceof RadioError;
const errName = e => (e && (e.name || e.constructor?.name)) || 'Error';
const pad = (v, n = 2) => String(v).padStart(n, '0');
/** time.strftime for the few formats the editor uses */
export function stamp(fmt, d = new Date()) {
  return fmt.replace(/%([YmdHMS])/g, (_, k) => ({ Y: d.getFullYear(), m: pad(d.getMonth() + 1), d: pad(d.getDate()),
    H: pad(d.getHours()), M: pad(d.getMinutes()), S: pad(d.getSeconds()) })[k]);
}

export function deepEqual(a, b) {
  if (a === b) return true;
  if (a === null || b === null || typeof a !== 'object' || typeof b !== 'object') return false;
  if (Array.isArray(a) !== Array.isArray(b)) return false;
  const ka = Object.keys(a), kb = Object.keys(b);
  return ka.length === kb.length && ka.every(k => Object.prototype.hasOwnProperty.call(b, k) && deepEqual(a[k], b[k]));
}

const CHANGED = "The radio's data has changed since you read it. Nothing was written.";

/** writes the blocks that differ, in the order of steps(): a write that is cut off leaves nothing on the radio that it
 * cannot read. base: what the radio must still hold where it was edited, and in all of a D-STAR list that was edited;
 * throws before writing anything if it does not. Returns what the radio holds afterwards in the blocks that differ, as
 * Map(address -> bytes). */
export async function write_channels(radio, base, img, progress = () => {}) {
  const todo = cp.blocks(base, img);
  if (!todo.length) throw new CodeplugError('There are no changes to write.');
  const lists = Object.keys(cp.KINDS).filter(k => list_differs(base, img, k));
  const look = [...new Set([...todo, ...lists.flatMap(list_blocks)])];
  const p = await Programming.enter(radio);
  let wrote = false;
  const plan = new Map(), held = Uint8Array.from(base);
  try {
    for (const a of look) {
      const cur = await p.read(a);
      held.set(cur, a);
      const m = cp.merge(a, base.subarray(a, a + 256), img.subarray(a, a + 256), cur);
      if (m === null) throw new Stale(CHANGED);
      if (todo.includes(a)) plan.set(a, m);
    }
    if (lists.some(k => list_differs(base, held, k))) throw new Stale(CHANGED);
    const want = Uint8Array.from(held);
    for (const [a, m] of plan) want.set(m, a);
    const writes = steps(held, want);
    for (const [i, [a, data]] of writes.entries()) {
      wrote = true;
      await p.write(a, data);
      progress((i + 1) / writes.length);
    }
    for (const a of todo) {
      if (!cp.sameBytes(await p.read(a), plan.get(a))) throw new RadioError('A block read back differently from what was written.');
    }
    return plan;
  } catch (e) {
    if (wrote) {
      const x = new RadioError((known(e) ? e.message : `The connection to the radio was lost (${errName(e)}). If the radio does not restart by itself, turn it off and on.`) +
        ' Some changes may be on the radio, others not. ' +
        'Read it again: your changes are kept, and writing them again finishes the job. To go back instead, read it ' +
        'again and restore the backup made before writing (Backups).');
      x.partial = true;
      throw x;
    }
    throw e;
  } finally {
    try { await p.leave(); } catch { /* the radio leaves programming mode by itself after a while */ }
  }
}

function csvRow(fields) {
  return fields.map(v => {
    const s = v === null || v === undefined ? '' : typeof v === 'boolean' ? (v ? 'True' : 'False') : String(v);
    return /[",\r\n]/.test(s) ? '"' + s.replaceAll('"', '""') + '"' : s;
  }).join(',') + '\r\n';
}

/** Python slice bounds a[x:y] */
function pySlice(x, y, n) {
  const f = v => v < 0 ? Math.max(0, v + n) : Math.min(v, n);
  const a = f(x), b = f(y);
  return [a, Math.max(a, b)];
}

/** what a carry() did beyond keeping the edits, for the user */
function told({ over, lost }) {
  const list = a => a.slice(0, 12).join('; ') + (a.length > 12 ? `; and ${a.length - 12} more` : '');
  return (over.length ? ` Also changed on the radio meanwhile, yours replaces it: ${list(over)}.` : '') +
    (lost.length ? ` Not taken over: ${list(lost)}.` : '');
}

/** one D-STAR list for the list of changes. A list with broken links shows what the radio makes of it. */
function shown(img, d, kind) {
  if (!d[kind === 'rpt' ? 'rpt_error' : 'csl_error']) return d[kind === 'rpt' ? 'repeaters' : 'callsigns'];
  const [addr, , size, , used] = cp.KINDS[kind];
  return (walk(img, kind) || []).filter(i => used(img.subarray(addr(i), addr(i) + size))).map(i => cp[kind === 'rpt' ? 'repeater' : 'callsign'](img, i));
}

export class State {
  /** serial: navigator.serial (or a stand-in); download(name, bytes, type): saves a file for the user;
   * openLink(port): a SerialLink-like connection to the radio */
  constructor({ serial = null, download = () => {}, openLink = SerialLink.open, keep = null } = {}) {
    this.serial = serial;
    this.download = download;
    this.keep = keep;                     // keep(name, bytes): stores a backup in the browser (app.js: IndexedDB)
    this.openLink = openLink;
    this.port = null;                     // the port chosen with Connect radio
    this.img = null;                      // the codeplug being edited
    this.base = null;                     // as read from the radio or the file
    this.from_radio = false;
    this.cut = null;                      // {base, img} of a write that broke off: the radio holds some of it, until it is read
    this.unfinished = false;              // ... and since: until the next complete write
    this.source = '';
    this.job = { state: 'idle', done: 0, error: '' };
    this.running = null;                  // the read or write in progress (a promise)
  }

  load(img, source, from_radio = false) {
    cp.decode(img);                       // throws CodeplugError for anything else
    this.img = img; this.base = img; this.source = source; this.from_radio = from_radio;
  }

  busy() {
    if (this.job.state !== 'idle' || this.img === null) throw new RadioError('Wait until the radio is finished.');
  }

  edit(n, form) {
    if (this.job.state !== 'idle') throw new RadioError('Wait until the radio is finished.');
    if (this.img === null) throw new CodeplugError('No codeplug is open.');
    this.img = cp.edit(this.img, n, form);
  }

  edit_group(g, name) { this.busy(); this.img = cp.set_group(this.img, g, name); }
  edit_list(sec, i, key, value) { this.busy(); this.img = cp.set_list(this.img, sec, i, key, value); }
  /** run an editing function f(img, ...a) on the codeplug being edited */
  apply(f, ...a) { this.busy(); this.img = f(this.img, ...a); }
  edit_setting(sid, value) { this.busy(); this.img = cp.set_menu(this.img, sid, value); }

  /** undo channel n, group name g, list entry (lst, i), menu setting, or everything */
  revert(n = null, group = null, lst = null, i = null, setting = null) {
    this.busy();
    const put = ranges => {
      const img = Uint8Array.from(this.img);
      for (const [a, b] of ranges) { const [x, y] = pySlice(a, b, img.length); img.set(this.base.subarray(x, y), x); }
      this.img = img;
    };
    if (lst === 'rpt' || lst === 'csl' || lst === 'rptnames') {     // a whole D-STAR list: its links tie the entries together
      put({ rpt: [[cp.RPT, cp.RPT_HT], [cp.RPT_HT, cp.RPT_HT + 4]],
        csl: [[cp.CSL, cp.CSL + 0x40 * cp.CSL_N], [cp.CSL_HT, cp.CSL_HT + 4]],
        rptnames: Object.values(cp.RPT_NAMES).map(([a, k]) => [a, a + 16 * k])}[lst]);
    } else if (setting !== null) {
      const m = cp.MENU_BY_ID.get(cp.pyStr(setting));
      if (!m) throw new TypeError('KeyError');
      put(cp.menu_ranges(m));
    } else if (lst !== null) {
      if (typeof lst !== 'string' || !Object.prototype.hasOwnProperty.call(cp.LISTS, lst)) throw new TypeError('KeyError');
      const d = cp.LISTS[lst];
      let ranges;
      if (i !== null) {
        if (typeof i === 'boolean') i = Number(i);
        if (!Number.isInteger(i)) throw new TypeError('TypeError');
        ranges = d.fields.map(f => {
          const a = f.addr(i);
          if (!Number.isInteger(a)) throw new TypeError('IndexError');
          return [a, a + f.size + (f.kind === 'fm' ? 1 : 0)];
        });
      } else {
        if (!d.pick) throw new TypeError('KeyError');
        ranges = [[d.pick[0], d.pick[0] + 1]];
      }
      put(ranges);
    } else if (group !== null) {
      const g = cp.number(group, 'Group', 0, cp.GROUPS - 1);
      const a = cp.GROUP_NAMES + 16 * g;
      put([[a, a + 16]]);
    } else if (n === null) {
      this.img = this.base;
    } else {
      n = cp.number(n, 'Channel', 0, cp.ALL - 1);
      this.img = cp.copy_channels(this.base, this.img, [n]);
    }
  }

  /** the TH-D74 the browser may use: the one chosen with Connect radio, one allowed before, or asks for one */
  async findPort(ask = true) {
    if (!this.serial) return null;
    const match = p => { const i = p.getInfo ? p.getInfo() : {}; return i.usbVendorId === USB_FILTER.usbVendorId && i.usbProductId === USB_FILTER.usbProductId; };
    const found = (await this.serial.getPorts()).filter(match);
    if (this.port && found.includes(this.port)) return this.port;
    if (found.length) return found[0];
    if (!ask) return null;
    return this.connect();
  }

  /** asks the user to choose the radio (needs a click); null if they did not */
  async connect() {
    if (!this.serial) return null;
    try {
      this.port = await this.serial.requestPort({ filters: [USB_FILTER] });
      return this.port;
    } catch {
      return null;
    }
  }

  /** what the radio held, as a file */
  backup_file() { this.download(this.backup_name(), this.base, 'application/octet-stream'); }
  /** ...-unfinished: what a write that broke off left behind, not a state to go back to */
  backup_name() { return stamp('before-write-%Y-%m-%d-%H%M%S') + (this.unfinished ? '-unfinished' : '') + '.od74'; }

  /** every write: the browser keeps what the radio held (Backups). file: it is saved as a file instead, here, while the
   *  click still lets the page save one; a later download could be blocked without a word */
  start_write(file = false) {
    if (this.job.state !== 'idle') throw new RadioError('The radio is busy.');
    if (this.img === null || !this.from_radio) throw new CodeplugError('Read the radio first. Only changes to what was read can be written.');
    if (cp.sameBytes(this.img, this.base)) throw new CodeplugError('There are no changes to write.');
    file = file || !this.keep;
    if (file) this.backup_file();
    this.job = { state: 'writing', done: 0, error: '' };
    this.running = this.write(!file);
  }

  async write(keep) {
    let r = null, nobackup = false;
    try {
      if (this.cut) throw new Stale('The last write broke off, so the radio no longer holds what was read. Read it again: your changes are kept.');
      const port = await this.findPort();
      if (!port) throw new RadioError('No radio found. Nothing was written. Connect it with USB, turn it on, and try again.');
      r = new Radio(await this.openLink(port));
      if (await r.cmd('ID') !== 'ID TH-D74') throw new RadioError('The device on USB did not answer as a TH-D74. Nothing was written.');
      // stored before the radio is touched, and only now: a try without a radio must not push out an older backup
      if (keep) {
        try { await this.keep(this.backup_name(), this.base); }
        catch { nobackup = true; throw new RadioError('This browser could not store the backup. Nothing was written. Save the backup as a file to go on.'); }
      }
      const held = await write_channels(r, this.base, this.img, f => { this.job.done = f; });
      const img = Uint8Array.from(this.img);
      for (const [a, d] of held) img.set(d, a);
      this.img = this.base = img;
      this.cut = null; this.unfinished = false;
      this.source = 'Radio, written ' + stamp('%H:%M');
      this.job = { state: 'idle', done: 1, error: '', note: 'Written and checked. The radio is restarting.' };
    } catch (e) {
      if (e && e.partial) this.cut = { base: this.base, img: this.img };
      if (known(e)) this.job = { state: 'idle', done: 0, error: e.message, stale: e instanceof Stale || !!e.partial, nobackup };
      else this.job = { state: 'idle', done: 0, error: `The connection to the radio was lost (${errName(e)}). ` +
        'Turn the radio off and on, then read it again: your changes are kept.', stale: true };
    } finally {
      if (r) { try { await r.close(); } catch { /* gone */ } }
    }
  }

  start_read(keep = false) {
    if (this.job.state !== 'idle') throw new RadioError('The radio is busy.');
    this.job = { state: 'reading', done: 0, error: '' };
    this.running = this.read(keep);
  }

  /** keep: put the unsaved edits on top of what the radio holds now */
  async read(keep = false) {
    let r = null;
    try {
      const port = await this.findPort();
      if (!port) throw new RadioError('No radio found. Connect it with USB, turn it on, and try again.');
      r = new Radio(await this.openLink(port));
      if (await r.cmd('ID') !== 'ID TH-D74')
        throw new RadioError('The device on USB did not answer as a TH-D74. If the radio is in programming mode, turn it off and on again.');
      if (!(await r.cmd(`ZR ${MIRROR.toString(16).toUpperCase().padStart(8, '0')},4`)).startsWith('ZR '))
        throw new RadioError("This radio does not run the Kenwouldn't firmware, which the editor needs to read it.");
      const img = new Uint8Array(cp.IMAGE_SIZE);
      let len = 0;
      while (len < cp.IMAGE_SIZE) {
        const n = Math.min(BLOCK, cp.IMAGE_SIZE - len);
        img.set(await r.block(MIRROR + len, n), len);
        len += n;
        this.job.done = len / cp.IMAGE_SIZE;
      }
      const edited = this.img !== null && !cp.sameBytes(this.base, this.img), cut = keep ? this.cut : null;
      // What a write that broke off touched is set back to what it was before, then the edits as they are now go on top.
      // Nobody has to know how far it got: an edit undone or changed since does not stay on the radio unseen, a list it
      // touched becomes the page's as a whole, and every difference from the radio is in the list of changes.
      const undo = cut ? carry(cut.img, cut.base, img, { whole: true }) : { img, over: [], lost: [] };
      const c = keep && edited ? carry(this.base, this.img, undo.img) : { img: Uint8Array.from(undo.img), over: [], lost: [] };
      // a write on top of half a write: its lists may have been broken before. Unless the edits mend them they stay as they are
      let broken = false;
      if (cut) for (const kind of Object.keys(cp.KINDS)) {
        try { cp.chain(c.img, kind); } catch (e) {
          if (!(e instanceof CodeplugError)) throw e;
          broken = true;
          if (!list_differs(c.img, img, kind)) continue;
          list_copy(c.img, img, kind);
          c.lost.push(e.message.replace(/^The (.*) (links|has) .*$/, '$1') + ' (it was broken before that write)');
        }
      }
      if (cut) {
        const all = carry(cut.base, cut.img, img, { whole: true });              // (it may have broken off before the first or after the last block)
        if (undo.lost.length > 0 || !cp.sameBytes(undo.img, img)) this.unfinished = all.lost.length > 0 || !cp.sameBytes(all.img, img);       // (else nothing was stored: as it was)
        if (cp.menu_value(c.img, cp.MENU_BY_ID.get('654')) !== 1) undo.lost = undo.lost.filter(x => !x.startsWith('654 '));       // off: no interval to miss
      }
      this.load(img, 'Radio, read ' + stamp('%H:%M'), true);
      this.job = { state: 'idle', done: 1, error: '', note: '' };
      this.img = c.img; this.cut = null;
      if (cut || (keep && edited)) {
        const lost = [...new Set([...undo.lost, ...c.lost])], over = [...new Set([...undo.over, ...c.over])], none = cp.sameBytes(c.img, img);
        const lists = cut ? Object.keys(cp.KINDS).filter(k => list_differs(cut.base, cut.img, k) && list_differs(c.img, img, k)).map(k => LIST_NAME[k]) : [];
        this.job.note = 'Radio read again. ' + (edited
          ? !none ? 'Your changes are kept: check them, then write.' : lost.length ? 'There is nothing to write.' : 'It already holds all your changes.'
          : none ? lost.length ? 'There is nothing to write.' : 'It holds nothing of the write that broke off.' : 'The changes listed take back what the write that broke off left' + (broken ? '.' : ': write them.')) + told({ over, lost }) +
          (lists.length && !broken ? ` The ${lists.join(' and the ')} in the page ${lists.length > 1 ? 'replace' : 'replaces'} the radio's: if you changed ${lists.length > 1 ? 'one' : 'it'} on the radio since, see the changes listed.` : '') +
          (broken ? ' Restore a backup to repair the list: nothing in the lists can be written before.' : '');
        this.job.warn = lost.length > 0;
      }
    } catch (e) {
      if (known(e)) this.job = { state: 'idle', done: 0, error: e.message };
      else this.job = { state: 'idle', done: 0, error: `The connection to the radio was lost (${errName(e)}).` };
    } finally {
      if (r) { try { await r.close(); } catch { /* gone */ } }
    }
  }

  /** put a backup's data over what the radio holds, as edits: they are listed, checked and written like any others.
   * Unsaved edits are replaced. */
  restore(bytes) {
    if (this.job.state !== 'idle') this.busy();
    if (!this.from_radio) throw new CodeplugError('Read the radio first. A backup is compared with what the radio holds, and only the differences are written.');
    if (this.cut) throw new CodeplugError('The last write broke off, so the radio no longer holds what was read. Read it again, then restore the backup.');
    cp.decode(bytes);
    const c = carry(this.base, bytes, this.base, { check: true });
    this.img = c.img;
    const n = this.changes().length;
    return { ok: true, warn: c.lost.length > 0 || other_radio(this.base, bytes),
      note: (n ? `${n} ${n === 1 ? 'difference' : 'differences'} from the backup: check, then choose Write to radio.`
        : c.lost.length ? 'There is nothing to write.' : 'The radio already holds everything from this backup that the editor writes.') +
        (other_radio(this.base, bytes) ? ' This backup was made from another radio.' : '') + told(c) };
  }

  view() {
    const d = { loaded: this.img !== null, source: this.source, job: this.job, serial: !!this.serial };
    if (this.img !== null) {
      Object.assign(d, cp.decode(this.img), { changes: this.changes(), from_radio: this.from_radio, menu_defs: cp.MENU,
        tones: cp.TONES, dcs: cp.DCS });
    }
    return d;
  }

  changes() {
    const out = [];
    for (const n of cp.changed(this.base, this.img)) {
      const old = cp.channel(this.base, n), nw = cp.channel(this.img, n);
      if (!old && !nw) { out.push({ section: 'channel', n, kind: 'Clear', label: `what is left of channel ${cp.label(n)}, which is not in use`, was: '' }); continue; }
      out.push({ section: 'channel', n, kind: !old ? 'Add' : !nw ? 'Delete' : 'Change',
        label: `channel ${cp.label(n)} ${(nw || old).name}`,
        was: old && nw && old.name !== nw.name ? old.name : '' });
    }
    const lb = cp.lists(this.base), li = cp.lists(this.img);
    for (const [sec, d] of Object.entries(li)) {
      if ((d.pick ?? null) !== (lb[sec].pick ?? null) || ('pick' in d) !== ('pick' in lb[sec])) {
        out.push({ section: 'list', list: sec, n: null, kind: 'Change', was: '',
          label: `${d.title}: in use ` + (d.pick === null ? 'none' : d.rows[d.pick].row) });
      }
      d.rows.forEach((r, k) => {
        const o = lb[sec].rows[k];
        if (d.fields.some(f => r[f.key] !== o[f.key])) {
          const show = d.fields.filter(f => r[f.key]).map(f => r[f.key]).join(' ') || '(empty)';
          const was = d.fields.filter(f => o[f.key]).map(f => o[f.key]).join(' ');
          out.push({ section: 'list', list: sec, n: r.i, kind: 'Change', label: `${d.title} ${r.row}: ${show}`, was });
        }
      });
    }
    const mb = cp.menu(this.base), mi = cp.menu(this.img);
    cp.MENU.forEach((m, k) => {
      if (!deepEqual(mb[k].value, mi[k].value)) {
        out.push({ section: 'setting', n: m.id, kind: 'Set', was: mb[k].text, label: `${m.menu} ${m.label} to ${mi[k].text}` });
      }
    });
    const ob = cp.dstar_lists(this.base), oi = cp.dstar_lists(this.img);
    for (const [kind, title, all] of [['rpt', 'repeater', 'repeaters'], ['csl', 'callsign list entry', 'callsign list entries']]) {
      const lo = shown(this.base, ob, kind), ln = shown(this.img, oi, kind);
      const show = r => `${cp.strip(r.call)} ${r.name}`;
      const old = new Map(lo.map(r => [r.i, r])), nw = new Map(ln.map(r => [r.i, r]));
      const before = out.length;
      for (const i of [...new Set([...old.keys(), ...nw.keys()])].sort((a, b) => a - b)) {
        if (!old.has(i) || !nw.has(i) || !deepEqual(old.get(i), nw.get(i))) {
          const k = !old.has(i) ? 'Add' : !nw.has(i) ? 'Delete' : 'Change';
          out.push({ section: kind, n: i, kind: k, label: `${title} ${show(nw.get(i) || old.get(i))}`,
            was: k === 'Change' && show(old.get(i)) !== show(nw.get(i)) ? show(old.get(i)) : '' });
        }
      }
      if (!deepEqual(lo.filter(r => nw.has(r.i)).map(r => r.i), ln.filter(r => old.has(r.i)).map(r => r.i)))
        out.push({ section: kind, n: null, kind: 'Reorder', label: all, was: '' });
      if (out.length === before && list_differs(this.base, this.img, kind))        // nothing to see, but bytes to write
        out.push({ section: kind, n: null, kind: 'Repair', label: `the links of the ${all}`, was: '' });
    }
    for (const [kind, names] of Object.entries(oi.rpt_names)) {
      names.forEach((b, j) => {
        const a = ob.rpt_names[kind][j];
        if (a !== b) out.push({ section: 'rptnames', n: j, kind: 'Rename', label: `repeater ${kind} ${j} to ${b}`, was: a });
      });
    }
    for (let g = 0; g < cp.GROUPS; g++) {
      const old = cp.group_name(this.base, g), nw = cp.group_name(this.img, g);
      if (old !== nw) out.push({ section: 'group', n: g, kind: 'Rename', label: `group ${g} to ${nw}`, was: old });
    }
    return out;
  }

  csv() {
    const d = cp.decode(this.img);
    let out = csvRow(['Channel', 'Name', 'RX MHz', 'TX MHz', 'Radio mode', 'Mode', 'Call type', 'Target', 'Timeslot',
      'Color code', 'RAN', 'DG-ID', 'UR call', 'RPT1', 'RPT2', 'Tone', 'Group', 'Scan skip']);
    const g = (c, k) => Object.prototype.hasOwnProperty.call(c, k) ? c[k] : '';
    for (const c of d.channels) {
      const kind = !('private' in c) ? '' : c.private ? 'private' : 'group';
      out += csvRow([c.n, c.name, cp.pyFixed(c.freq / 1e6, 6), cp.pyFixed(c.tx / 1e6, 6), c.stock,
        c.mode + (c.rxonly ? ' (receive only)' : ''), kind, g(c, 'target'), g(c, 'slot'),
        g(c, 'cc'), g(c, 'ran'), g(c, 'dgid'), c.ur, g(c, 'rpt1'), g(c, 'rpt2'),
        c.tone, c.group === null ? '' : d.groups[c.group], c.skip ? 'yes' : '']);
    }
    return out;
  }

  // ------------------------------------------------------------ the page's API: the Python server's paths

  /** GET path: an object, or for /api/file and /api/csv {name, data, type}. Throws Error(message). */
  get(path) {
    return this.answer(() => {
      const st = stamp('%Y-%m-%d-%H%M');
      if (path === '/api/state') return this.view();
      if (path === '/api/job') return this.job;
      if ((path === '/api/file' || path === '/api/csv') && this.img === null) throw new CodeplugError('No codeplug is open.');
      if (path === '/api/file') return { name: `codeplug-${st}.od74`, data: this.img, type: 'application/octet-stream' };
      if (path === '/api/csv') return { name: `channels-${st}.csv`, data: this.csv(), type: 'text/csv; charset=utf-8' };
      throw new CodeplugError('Not found.');
    });
  }

  /** POST path with a JSON text, or the file's bytes for /api/open and /api/restore. Throws Error(message). */
  post(path, body = '') {
    return this.answer(() => {
      const raw = body instanceof ArrayBuffer ? new Uint8Array(body) : body;
      if (raw.length > 4 * cp.IMAGE_SIZE) throw new CodeplugError('That file is too large to be a codeplug.');
      const json = () => {
        try { return JSON.parse(typeof raw === 'string' ? raw : new TextDecoder().decode(raw)); } catch (e) { throw new CodeplugError(e.message); }
      };
      const empty = typeof raw === 'string' ? raw === '' : raw.length === 0;
      const q = path === '/api/open' || path === '/api/restore' ? null : ['/api/read', '/api/write', '/api/revert'].includes(path) && empty ? {} : json();
      const opt = k => q !== null && typeof q === 'object' && Object.prototype.hasOwnProperty.call(q, k) ? q[k] : null;
      const req = k => {
        if (q === null || typeof q !== 'object' || Array.isArray(q)) throw new TypeError('not a dict');
        if (!Object.prototype.hasOwnProperty.call(q, k)) throw new TypeError(`KeyError: ${k}`);
        return q[k];
      };
      if (path !== '/api/open' && path !== '/api/restore' && (q === null || typeof q !== 'object' || Array.isArray(q))) throw new TypeError('not a dict');
      if (path === '/api/read') this.start_read(cp.truthy(opt('keep')));
      else if (path === '/api/write') this.start_write(q.file === true);
      else if (path === '/api/restore') return this.restore(raw instanceof Uint8Array ? raw : new TextEncoder().encode(raw));
      else if (path === '/api/channel') this.edit(req('n'), req('form'));
      else if (path === '/api/group') this.edit_group(req('g'), req('name'));
      else if (path === '/api/repeater') this.apply(cp.set_repeater, opt('i'), req('form'));
      else if (path === '/api/callsign') this.apply(cp.set_callsign, opt('i'), req('form'));
      else if (path === '/api/dlist') {
        if (req('op') === 'delete') this.apply(cp.list_delete, req('kind'), req('i'));
        else this.apply(cp.list_move, req('kind'), req('i'), req('op') === 'up' ? -1 : 1);
      } else if (path === '/api/rptname') this.apply(cp.set_rpt_name, req('kind'), req('j'), req('name'));
      else if (path === '/api/setting') this.edit_setting(req('id'), opt('value'));
      else if (path === '/api/list') this.edit_list(req('list'), opt('i'), req('key'), opt('value'));
      else if (path === '/api/revert') this.revert(opt('n'), opt('group'), opt('list'), opt('i'), opt('setting'));
      else if (path === '/api/open') this.load(typeof raw === 'string' ? new TextEncoder().encode(raw) : Uint8Array.from(raw), 'File');
      else throw new CodeplugError('Not found.');
      return { ok: true };
    });
  }

  answer(f) {
    try {
      return f();
    } catch (e) {
      throw new Error(known(e) ? e.message : 'The request was not understood.');
    }
  }
}
