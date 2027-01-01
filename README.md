<p align="center">
  <img src="docs/logo.svg" alt="Kenwouldn't. So we did." width="480">
</p>

<h1 align="center">Kenwouldn't</h1>

<p align="center">
  <b>Digital voice modes for the Kenwood TH-D74, a fork of 0xD74</b><br>
  DMR · YSF · NXDN · M17 · P25 · POCSAG, on the radio's own DSP, alongside stock FM, D-STAR and APRS
</p>

<p align="center">
  <img alt="Licence: GPL-2.0-or-later" src="https://img.shields.io/badge/licence-GPL--2.0--or--later-blue">
  <img alt="Radio: TH-D74 firmware V1.11" src="https://img.shields.io/badge/radio-TH--D74%20V1.11-orange">
  <img alt="Host: macOS, Linux" src="https://img.shields.io/badge/host-macOS%20%7C%20Linux-lightgrey">
  <img alt="Status: beta" src="https://img.shields.io/badge/status-beta-yellow">
</p>

---

Kenwouldn't is a set of firmware modifications for the **Kenwood TH-D74** handheld (firmware **V1.11**). It adds digital
voice modes the radio was never sold with. The demodulators, modulators and vocoders run on the radio's own
TI C674x DSP; the user interface runs on its ARM9. There is no external hardware: you flash two patched firmware
segments, and the radio keeps every stock feature.

Kenwouldn't is a fork of [0xD74](https://github.com/jcmerg/0xD74) by jcmerg, which began as a fork of
[OpenD74](https://github.com/cspencer49519/OpenD74) by cspencer49519. The digital modes, the hotspot and pager functions, the installer and
the codeplug editor are their work. This fork corrects faults, checks the signals against the standards, and measures on the radio what
can be measured: see [What this fork changes](#what-this-fork-changes). Thanks to everybody it stands on: see [Credits](#credits-and-thanks).

Kenwouldn't is a private amateur radio project. It is not connected with Kenwood, nor with the projects it builds on, and none of them has
checked or endorsed it. Files that 0xD74 kept in the folder `0XD74` on the microSD are still found.

## Contents

- **[What this fork changes](#what-this-fork-changes)** · [What has been tested](#what-has-been-tested)
- [Features](#features)
- [Screenshots](#screenshots)
- [Known issues](#known-issues)
- [Important](#important)
- [How it works](#how-it-works-short)
- [Using it](#using-it) · [Codeplug editor](#codeplug-editor) · [APRS digipeater](#aprs-digipeater)
- **[Install](#install)** · [Build from source](#build) · [Flash by hand](#flash) · [Troubleshooting](#troubleshooting)
- [Changelog](CHANGELOG.md) · [Repository layout](#repository-layout) · [Credits](#credits-and-thanks) · [Licence](#licence)

## What this fork changes

Compared with 0xD74 V2.15. Kenwouldn't counts its versions anew from K1.0, which follows V2.15-f5. The [changelog](CHANGELOG.md) has every change.

- **M17 receive:** joining a call in progress works reliably (it failed in 12 of 24 simulated runs when the sender's extra data kept
  changing, now in none). Encrypted calls and data show as `M17 ENC` and `M17 DATA` instead of playing as noise.
- **DMR receive:** caller and talkgroup are read with bit errors too: at 2.5 % bit errors 97 % of the call headers instead of 9 %
  (simulated). With a talkgroup filter, weak calls stayed silent before.
- **P25 and YSF receive:** after a P25 call that broke off, a quiet channel no longer reads as new calls. A damaged frame early in a YSF VW
  call no longer costs voice.
- **Transmit filters:** P25 now has the standard's, about 1 to 1.5 dB better at a standard radio (simulated). NXDN's is closer to the
  specification: better at a standard radio (0.4 to 0.9 dB) and in the adjacent channel, slightly worse (0.2 to 0.3 dB) between two
  radios with this firmware, all simulated.
- **Transmit deviation** of DMR, YSF, NXDN, M17 and P25: it was computed 3.7 % too high (NXDN 7.8 %) and jumped after the first 40 ms.
  Now it is set from D-STAR's as measured on a radio.
- **After your own digital call** there was a dropout every 15 seconds. It is gone.
- **MMDVM terminal and hotspot mode:** several cases in which the transmitter stayed on, the radio stayed silent, or MMDVMHost could send no
  further call.
- **Text messages over DMR:** confirmed ETSI short data is shown and acknowledged, and a text that was cut says so.
- **Codeplug editor:** backups can be put back, no unsaved change is lost when you read again, a write that breaks off leaves the repeater
  and callsign lists readable, and the pager rubrics can be written.
- **Smaller ones:** a stray byte on USB or Bluetooth no longer swallows CAT commands, very long APRS packets no longer overwrite memory in the
  digipeater, `PAGES.CSV` keeps its lines whole.
- **Installer:** it reports a flash only as done when the radio confirmed it, and copes with slow ports on Linux.

FM, APRS, stock D-STAR and the radio's factory adjustment are left as Kenwood made them.

### What has been tested

**On one TH-D74, with V2.15-f5** (30 December 2026):
- Both parts flashed from Linux, checked by the radio, and the version read back.
- The deviation, one transmission of each mode at the lowest power, received off the air (its first 40 ms were not measured):

  | | D-STAR (stock) | DMR | M17 | YSF | P25 | NXDN |
  |---|---:|---:|---:|---:|---:|---:|
  | Nominal | 1200 Hz | 1944 Hz | 2400 Hz | 2700 Hz | 1800 Hz | 1050 Hz |
  | Measured | 1204 Hz | 1899 Hz | 2348 Hz | 2642 Hz | 1762 Hz | 1038 Hz |
  | Difference | +0.3 % | −2.3 % | −2.2 % | −2.1 % | −2.1 % | −1.1 % |

- DMR to the parrot through a duplex MMDVM hotspot, 18 calls: 0.5 to 2.2 % bit errors when the hotspot heard the radio at −62 dBm or
  better, 4 to 12.6 % at −69 dBm and below.
- The DMR carrier stays on during the other timeslot. **So do not transmit DMR on a shared repeater**, see
  [Transmit](#transmit-put-the-band-in-dv-mode-and-set-the-ur-call). Whether the radio can switch its carrier per timeslot is being
  tried out separately; it is not part of this version, and it may turn out not to be possible.

**On the computer only:** the corrections to the receivers and filters, to terminal and hotspot mode and to the text messages, with recorded, generated
or simulated signals; the signals of M17, DMR, YSF, NXDN and P25 also against a second,
independent decoder ([sdrpp-air-interface-analyzer](https://github.com/UnImAtrIXzEr0/sdrpp-air-interface-analyzer)), and YSF with two public
recordings of a Yaesu FTM-400D.

**Not tested on a radio yet:** those corrections in everyday use, the codeplug editor with a real radio, battery life, and the new power-on
logo and name: the V2.15-f5 that was flashed still had the old ones, and no firmware has been built with the new ones yet. The next one
will show **K1.0**.

**Taken over from 0xD74:** where this README says *0xD74's tests*, and in the figures under [Known issues](#known-issues), the results are
those of 0xD74 or OpenD74 with their versions. This fork has not repeated them.

## Features

| Mode | Receive | Transmit | Voice codec |
|---|---|---|---|
| DMR (Tier II) | yes, caller ID, talker alias + talkgroup names | hotspot and direct calls; [not on shared repeaters](#transmit-put-the-band-in-dv-mode-and-set-the-ur-call) (group / private call, TS1/TS2, color code) | AMBE+2 |
| YSF / System Fusion (DN = V/D mode 2, VW = voice FR; V/D mode 1 receive only) | yes | yes (DG-ID; DN or VW, menu 653) | AMBE+2 (DN), IMBE (VW) |
| NXDN48 | yes | yes (talk group / unit call, RAN) | AMBE+2 |
| M17 | yes | yes | Codec2 3200 |
| P25 Phase 1 | yes, caller ID + talkgroup | yes (group / unit call) | IMBE |
| DMR text messages | yes, in the APRS message list | yes, from the APRS message screen (`DM<ID>`) | – |
| POCSAG pager | yes, as APRS-style messages | yes, from the APRS message screen (text, numeric or tone) | – |
| D-STAR | stock, **on both bands at once** | stock; **MMDVM terminal and hotspot modes** | stock |
| FM, APRS | stock | stock; **standalone APRS digipeater** | stock |


Also included:

- **Dual D-STAR receive.** Both bands can be in DV (or one in DV and the other in DR) and both
  decode D-STAR at the same time; the voices are mixed (menu 910 balance).
- **A codeplug editor** in the browser, one HTML file with nothing to install, that knows every mode and the whole codeplug: channels with proper fields for
  talkgroup, timeslot, color code, RAN and DG-ID, scan limits and call channels, group names, all menu settings, the
  D-STAR repeater and callsign lists, DTMF, APRS texts and FM radio memories. It reads the radio over USB and writes back
  only what you changed. See [Codeplug editor](#codeplug-editor).
- **MMDVM terminal mode.** The radio acts as an MMDVM modem on
  USB or Bluetooth: D-STAR, DMR, YSF, P25 and NXDN from the host play on band A, and PTT sends your voice to the host
  with the transmitter **off** (menu 997). See [MMDVM terminal mode](#mmdvm-terminal-mode-bluedv-mmdvmhost).
- **MMDVM hotspot mode.** The same USB/Bluetooth modem link with the transmitter
  **on**: band A becomes the RF side of a D-STAR hotspot. Calls from the host go out on band A's frequency (the radio
  keys up by itself), and D-STAR heard on band A goes to the host (menu 997). See
  [MMDVM hotspot mode](#mmdvm-hotspot-mode).
- **A standalone APRS digipeater.** UIdigipeat, UIflood, UItrace and Digipeat(MyCall) with
  aliases and duplicate check, in APRS menu 590–598. See [APRS digipeater](#aprs-digipeater).
- **Per-channel receive modes.** Each channel listens only for what it is meant for: a memory name prefix or the UR
  call picks the mode.
- **Received calls in the stock D-STAR call display**, with the caller, the UR field (talkgroup and timeslot, DG-ID, RAN,
  NAC or CAN) and a message line, in DV and DR. The large pop-up shows the talkgroup's name and the timeslot and color
  code (or NAC, DG-ID, RAN, CAN) in its repeater lines. They also go into the radio's RX history. DMR names come from an
  SD-card database.
- **Mode icons** DMR, YSF, NXD, M17 and P25 in place of DV/DR while one of these calls is on the band, or while UR
  selects the mode.
- **UR-field transmit targets.** Type `TG91`, `YSF`, `NX10`, `M17ECHO` or `P2510` as the UR call in DV mode.
- **Menu items** for DMR ID, DMR color code, NXDN ID, Pager RIC, Frequency Trim, MMDVM and P25 NAC
  (Configuration → System 992–998), and Voice AGC, DMR RX filter, DMR OVCM, YSF TX, Position TX and DMR APRS ID (Digital Modes 650–655), and Pager TX Rate, Pager TX Call, Pager RX and Pager Clock (Pager 660–663), Rubric 1–10 (Rubrics 670–679). Menu 991 shows this firmware's version (K1.0, also shown as "Current Version" in
  programming mode), while CAT `FV` still reports V1.11 so Kenwood's software keeps working.
- **Text messages over DMR** (BrandMeister's SMS and other radios), written and read like APRS messages. See
  [Text messages over DMR](#receive-each-channel-monitors-what-it-is-for).
- **Pager messages** in the stock APRS message list, with pop-up and beep; **pages sent** from the same screen;
  DAPNET **Skyper rubrics** and the **DAPNET clock**.
- **SD-card logs:** received calls (last heard) and pages, as CSV.
- **A full-screen power-on logo**, replaceable with any 240 × 180 image.
- **A single-band status strip** for the hidden band.
- **A one-command installer**: give it Kenwood's V1.11 updater and it guides you through the rest, once [`build.py`](#install) has built the firmware.
  See [Install](#install).

> **Status:** hobby modifications. Expect rough edges, and read [What has been tested](#what-has-been-tested) and
> [Known issues](#known-issues) first. 0xD74's tests were on a TH-D74E (and a TH-D74A for the OpenD74 base) against an MMDVM duplex hotspot:
> parrots and echoes for every mode, and BrandMeister for DMR.
>
> **This is the current source, not a tested release.** The new name and the power-on screen have not been built into a firmware yet, let
> alone been seen on a radio, and most of this fork's corrections have been tested on the computer only. There is no finished firmware to
> download.

## Screenshots

These five pictures are **generated illustrations**, neither photos nor copies of the radio's screen. The texts are the ones the
firmware's code puts there; the font, the shapes and the colors are ours and the radio's look different. Callsign, frequencies and
talkgroup are made up. They are drawn by `tools/readme_screens.py`.

<table>
  <tr>
    <td align="center"><img src="docs/images/gen_power_on.png" width="240"><br><sub><b>Power-on screen</b> of this fork<br>(<code>make arm LOGO="--image your.png"</code>)</sub></td>
    <td align="center"><img src="docs/images/gen_main_dmr.png" width="240"><br><sub><b>DMR on band B</b>: talkgroup and<br>timeslot from the UR call</sub></td>
    <td align="center"><img src="docs/images/gen_rx_dmr.png" width="240"><br><sub><b>DMR call received</b>: talkgroup name,<br>timeslot, color code, caller</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/images/gen_rx_m17_enc.png" width="240"><br><sub><b>Encrypted M17 call</b>:<br>shown, not played</sub></td>
    <td align="center"><img src="docs/images/gen_rx_m17_data.png" width="240"><br><sub><b>M17 data call</b>: shown, not played<br>(new in this fork)</sub></td>
    <td></td>
  </tr>
</table>

The pictures below are **real copies of the radio's screen**, taken by jcmerg with 0xD74 V2.14 and earlier; this fork has not changed
these screens. They come from the radio's framebuffer over USB with `tools/thd74dbg.py shot` (needs a `DEBUG=1` or `CRASHLOG=1` build,
see [Build](#build); `shot --read` is meant for the normal build and has not been tried on a radio yet). Callsigns, names and IDs are
blanked.

<table>
  <tr>
    <td align="center"><img src="docs/images/main_dmr.png" width="240"><br><sub><b>DMR</b>: talkgroup and timeslot<br>from the UR call (<code>TG91</code>)</sub></td>
    <td align="center"><img src="docs/images/main_dmr_private.png" width="240"><br><sub><b>DMR private call</b><br>(<code>PC9990</code>)</sub></td>
    <td align="center"><img src="docs/images/rx_dmr.png" width="240"><br><sub><b>DMR call received</b>: talkgroup name,<br>timeslot, color code (caller blanked)</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/images/main_ysf.png" width="240"><br><sub><b>YSF</b> (<code>YSF</code>)</sub></td>
    <td align="center"><img src="docs/images/main_m17.png" width="240"><br><sub><b>M17</b> (<code>M17ECHO</code>)</sub></td>
    <td align="center"><img src="docs/images/main_nxdn.png" width="240"><br><sub><b>NXDN</b> (<code>NX10</code>)</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/images/main_p25.png" width="240"><br><sub><b>P25</b> (<code>P2510</code>)</sub></td>
    <td align="center"><img src="docs/images/menu_audio.png" width="240"><br><sub><b>Digital Modes</b>: voice AGC,<br>DMR RX and OVCM, menus 650–652</sub></td>
    <td align="center"><img src="docs/images/menu_ysf.png" width="240"><br><sub><b>YSF TX</b> DN or VW and<br><b>Position TX</b>, menus 653–654</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/images/menu_pager.png" width="240"><br><sub><b>POCSAG pager</b>: menus 660–663</sub></td>
    <td align="center"><img src="docs/images/menu_pager_rx.png" width="240"><br><sub><b>Pager RX</b>: own pages, named RICs<br>or everything</sub></td>
    <td align="center"><img src="docs/images/menu_rubrics.png" width="240"><br><sub><b>DAPNET rubrics</b>: menus 670–679</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/images/menu_hotspot.png" width="240"><br><sub><b>MMDVM</b>: off, terminal or hotspot<br>mode, menu 997</sub></td>
    <td align="center"><img src="docs/images/hot_main.png" width="240"><br><sub><b>MMDVM hotspot mode</b></sub></td>
    <td align="center"><img src="docs/images/term_main.png" width="240"><br><sub><b>MMDVM terminal mode</b></sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/images/term_rx.png" width="240"><br><sub><b>Host call</b> in terminal mode<br>(test header from <code>tools/mmdvm_test.py</code>)</sub></td>
    <td align="center"><img src="docs/images/menu_digi.png" width="240"><br><sub><b>APRS digipeater</b>: menus 590–598</sub></td>
    <td align="center"><img src="docs/images/menu_digi_flood.png" width="240"><br><sub><b>UIflood</b> and <b>UItrace</b> settings<br>in the same group</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/images/menu_position.png" width="240"><br><sub><b>Position TX</b>: with [BCN], with your calls<br>or at an interval, menu 654</sub></td>
    <td align="center"><img src="docs/images/sms.png" width="240"><br><sub><b>Text message over DMR</b> to<br>BrandMeister (<code>DM262993</code>)</sub></td>
    <td align="center"><img src="docs/images/menu_ids.png" width="240"><br><sub><b>IDs</b>: DMR ID, NXDN ID and Pager RIC<br>(Configuration → System)</sub></td>
  </tr>
</table>

The codeplug editor of this fork, with made-up data:

<table>
  <tr>
    <td align="center" colspan="2"><img src="docs/images/editor_channels.png" width="720"><br><sub><b>Channels</b>: every
      mode with its own fields</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/images/editor_edit.png" width="355"><br><sub><b>Editing</b> a DMR channel</sub></td>
    <td align="center"><img src="docs/images/editor_callsigns.png" width="355"><br><sub><b>Callsign list</b>:
      reflectors and stations to call</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="docs/images/editor_settings.png" width="355"><br><sub><b>Settings</b>: every menu setting,
      by the radio's menu numbers</sub></td>
    <td align="center"><img src="docs/images/editor_repeaters.png" width="355"><br><sub><b>Repeater list</b>: the D-STAR
      repeater list used in DR mode</sub></td>
  </tr>
</table>

## Known issues

- **Frequency trim (menu 996).** D-STAR and FM don't mind a transmitter that is a few hundred Hz off, but
  MMDVM hotspots decode DMR, YSF, NXDN, M17 and P25 badly then: YSF at the test hotspot had 0.2–0.6% BER within ±50 Hz
  and broke up at 100 Hz. Both ends can be off: 1 ppm is 430 Hz at 433 MHz.

  **Menu → Configuration → System → 996 Frequency Trim** adds −20 to +20 steps to Kenwood's own setting of the radio's
  reference oscillator. The whole radio follows: both bands, transmit and receive, in every mode. One step is
  0.068 ppm: 30 Hz at 433 MHz, 10 Hz at 145 MHz (measured on one radio). A higher value is a higher frequency. The
  default is 0, which is Kenwood's alignment; the factory value itself is never changed. A new value counts from the
  next change of frequency or key-up. It is meant for your radio's own error, best measured on a warm radio against a
  GPS-locked receiver. The radio drifts as it warms up: the test radio went down by 0.3 ppm in the first 40 minutes, so
  one value cannot be exact both cold and warm. If a hotspot is off, correct it there (`RXOffset` in MMDVMHost).

  Up to V2.15 this was *Digital TX Trim*, in Hz and for digital key-ups only. A value set there counts as 0 now.

  If digital calls break up or do not get through although the signal is strong:
  1. Key up to a parrot.
  2. Read the BER in the hotspot's log or dashboard.
  3. Step the trim, find where the BER rises on both sides, and take the middle.

  Versions up to V2.07 had an **Auto** setting that measured the hotspot's signal. It was too inexact and is gone; a radio
  set to Auto now uses 0 Hz. If Auto worked for you, note its value before you update and set it by hand.
- **DMR slot timing on a channel without a transmit shift is blind.** Without the walk, the D74 can't hear the hotspot between the
  wake-up and the call, so it puts its bursts a fixed time after the wake-up. That time was calibrated against an
  MMDVM_HS Dual Hat (v1.6.5, MMDVMHost 20240210) on a Pi Zero W, at 108 symbols for TS2 and 234 for TS1. A
  hotspot with different latency can need other values: if the hotspot logs "Downlink Activate" but no voice
  header, recalibrate. Build with `-DTX_SHIFT_SWEEP=36`, power-cycle the radio, make 8 key-ups, and see which
  ones the hotspot accepts. Each key-up *n* uses a shift of (*n*−1)×36 symbols. Then set `TX_SHIFT_SYMS` in
  `src/dsp/hook.c`. On a channel with a shift the call is timed from the downlink, so this doesn't apply.
- **Duplex hotspots need a good link.** A duplex hotspot hears much worse while it transmits its own downlink.
  A path that is fine for D-STAR, and for the DMR wake-up, can still lose DMR, YSF and NXDN voice. This happened
  in testing: the hotspot was behind a metal wall about 25 ft away. Move closer, or improve the antenna
  separation, before debugging anything else.
- **P25 NAC (menu 998).** A P25 hotspot or repeater silently ignores calls with the wrong NAC. **Auto** (the default)
  copies the NAC of the last P25 call the radio heard on a DV band whose UR is a P25 target, and uses 0x293
  (MMDVMHost's default) until it has heard one. Or type a fixed NAC as 1–3 hex digits (keys 2 and 3 give A–C and
  D–F by repeated presses). **If P25 transmit stops working, check menu 998 first**, or set it to a fixed 293.
- **P25 unit calls (`U<id>`) unlink Pi-Star's P25Gateway** from its talkgroup (relink from the dashboard or with
  a group call); they are only useful on systems that route unit calls.
- **Dual D-STAR: DR on one band only, and not kept across power-off.** Both bands can be DV, or one DV and one DR;
  DR on both bands at once is refused, because the D74 keeps a single DR route.
  When the radio is switched off with both bands digital, band B comes back in FM (the stock power-on check, kept
  as a safety net for now). With band A in DR, [MODE] on band B goes to DV. The received-call pop-up shows the
  most recent call.
- **MMDVM terminal mode** has been tested with D-STAR, YSF, P25, DMR and NXDN, but not with BlueDV for Windows. While
  997 = Terminal, DV/DR key-ups never go on the air, including APRS/D-PRS beacons sent in DV.
- **The display may stay dark when you key up in terminal mode** in DMR, YSF, P25 or NXDN. Over the air it lights as usual.
- **Watch for freezes during terminal-mode key-ups.** Test builds before V0.06b froze a few times. The likely cause, a task
  stack that was too small, is fixed, and about 30 key-ups since then ran without a freeze. If yours freezes, wait 40
  seconds before you pull the battery (a watchdog may restart it), and please report it.
- **Set the mic to Medium** (menu 112 Mic Sensitivity) for DMR, YSF and NXDN. On High, a parrot that checks levels
  called the audio too loud. Versions before V0.06b sent these modes 6 dB too quiet.
- **MMDVM hotspot mode does D-STAR and POCSAG pages only.** D-STAR works with MMDVMHost / Pi-Star / WPSD
  and the D74 as their modem. It needs band A in **DV**
  (not DR). A call that starts within about 0.2 s of the hotspot's own transmission ending (for example a reflector
  echo) is caught by late entry, while the receiver is still turning around: the host gets its header only from the
  slow data. Later calls arrive with their header.
- **Only one voice call at a time** in our modes. During an M17 call, DMR/YSF/NXDN/P25 voice on the other band is detected but not
  decoded until the call ends.
- **The receivers pause while we transmit** in DMR, YSF, NXDN, M17 or P25. During your own digital key-up our
  receivers decode nothing. This keeps the transmitter on time: the AMBE+2 encoder uses most of each 0.5 ms DSP
  block while it runs.
- **DSP headroom** (memory: V2.14, from the linker map; cycles: measured on the radio with V2.01, decoding has become cheaper since; not measured again for this fork). The DSP has no
  other memory the stock firmware leaves free: new features have to fit in what is left here.

  | Memory region | Size | Used | Free | Holds |
  |---|---:|---:|---:|---|
  | L2 (fast internal RAM) | 48 KB | 43.5 KB | **4.5 KB** | hot code and data of the vocoders and receivers |
  | DDR, image window | 488 KB | 407.2 KB | **80.8 KB** | the rest of our code and data |
  | DDR, HIRX | 64 KB | 63.2 KB | 0.8 KB | receiver state |
  | DDR, HIBSS | 32 KB | 31.7 KB | 0.3 KB | Codec2 work space, AGC |
  | DDR, HIFREE | 32 KB | 32 KB | 0 | the two stacks (receive and transmit, 16 KB each) |
  | DDR, HIENC | 32 KB | 26 KB | 6 KB | AMBE+2 encoder state |

  | CPU per 0.5 ms block (budget 139,205 cycles) | Average | Worst |
  |---|---:|---:|
  | Receive, idle or with DMR traffic | 30k–50k | 75k–110k |
  | Transmit (encoder and modulator) | — | 123k (one block at 143k, nothing lost) |

- **A short click** can be heard as a digital signal starts.

## Important

* **Amateur radio use only.** Transmit only where your licence allows it. There is no encryption support, and none
  is planned.
* **You flash at your own risk.** The flasher refuses to write below flash `0x00200000`, where the bootloader lives,
  so a bad image can always be replaced from programming mode (**PTT + 1** at power-on). That includes the stock
  segments or Kenwood's own Windows updater. Even so, nothing here is endorsed by Kenwood, and it can void your
  warranty.
* **No Kenwood firmware is included or distributed.** You need a copy of Kenwood's TH-D74 V1.11 updater. The installer or build extracts
  the stock segments from it and patches them locally. The resulting images contain Kenwood's code: do not
  redistribute them.
* **No finished firmware, and why.** Kenwouldn't contains voice codecs. AMBE+2 (DMR, YSF DN, NXDN) may be covered by patents in
  your country, and P25's and YSF VW's IMBE runs on the same code. **This project grants no patent licence.** So there is no
  compiled firmware here, neither in the repository nor in the releases: you [build it yourself](#install) with one command.
  The codec, [xombe](https://github.com/x0rro/xombe), is not included as a whole either (only this project's changes to it and the IMBE part): the build fetches its pinned release from its own
  project and applies this project's changes. Check whether you need a licence, and get it from the patent holder, before you build,
  use or pass on the firmware. Please don't publish images or patch files you built.
* This is a free, non-commercial amateur radio project.
* Not affiliated with Kenwood / JVCKENWOOD, DVSI, or any network named here.

## How it works (short)

The TH-D74 has an ARM9 application processor and a TI C674x DSP. The DSP demodulates and modulates all baseband
audio, and its firmware image (flash segment `DATA_00E0`) is loaded at boot without a signature check.

**DSP patch (`src/dsp`).** It hooks the DSP's 0.5 ms audio loop. On receive, it runs a shared 4FSK front end on the
FM discriminator of both bands: DMR, YSF, M17 and P25 at 4800 sym/s, NXDN at 2400 sym/s, POCSAG at 512, 1200 and 2400 bit/s. Decoded
voice (AMBE+2, IMBE or Codec2) is mixed into the speaker path. On transmit in DV mode, it replaces the GMSK modulator
input with 4FSK baseband. The source is the microphone, encoded by xombe's AMBE+2 encoder for DMR/YSF/NXDN
(for P25 its voice model is re-quantized as IMBE), or by Codec2 for M17. There is no D-STAR transcoding. The
encoders run in short steps, one per 0.5 ms block, inside the DSP's time budget, and the receivers pause meanwhile.
The DSP code is built with TI's C6000 compiler.

**ARM patch (`src/arm`).** It lives in unused space in the `FIRMWARE` segment, together with a few redirected table
entries and calls. It provides:
- received calls in the stock D-STAR call display, and the mode icons;
- the UR-field mode selector and per-channel receive modes;
- the DMR repeater walk;
- the menu items;
- dual D-STAR receive;
- MMDVM terminal and hotspot modes;
- the APRS digipeater;
- SD-card lookups and logs;
- pager and DMR text messages in the stock APRS message list;
- the power-on logo and the version.

## Using it

### Receive: each channel monitors what it is for

| Channel | Listens for |
|---|---|
| DV / DR mode, UR = a mode target (below) | that mode only (DMR, YSF, NXDN, M17 or P25) |
| DV / DR mode, any other UR | D-STAR (stock) |
| FM memory channel named `DMR…`, `YSF…`, `NXDN…`, `M17…` or `P25…` | that mode only |
| any other FM channel or VFO | FM + POCSAG pages (menu 662 Pager RX can turn them off or limit them) |

Memory names are matched by prefix, ignoring case: `DMR HS`, `m17 local` and so on. On a digital-only channel the
stock audio is muted while a signal plays that we are not decoding. This keeps, for example, D-STAR traffic on a
shared hotspot frequency from coming through as noise.

**DMR receive filter (menu 651 DMR RX).** It applies to a DV/DR channel whose UR is a DMR target:

| Setting | Plays |
|---|---|
| `TG Filter` | only group calls to the UR's talkgroup (`TG91`), on either timeslot |
| `TS Filter` | every call on the UR's timeslot (`TG91` = TS2, `TG91/1` or a memory name `… TS1` = TS1) |
| `TG+TS Filter` | only group calls to that talkgroup on that timeslot |
| `Monitor` (default) | every call |

A call you join late stays muted under `TG Filter` until its embedded LC names the talkgroup (under a second). The
timeslot comes from the repeater's CACH; a simplex hotspot sends none, so there the timeslot filter lets everything
through. Channels without a DMR target, such as `DMR…` memory channels, play every call. When both timeslots carry
calls that pass, the radio follows the first one it hears until that call ends.

**DMR OVCM (menu 652).** `On`: a call that has OVCM set (open voice channel mode, a flag in its link control that
lets radios it is not addressed to listen in) passes `TG Filter` whatever its talkgroup or target. The timeslot
filter still applies. `Off` (default): such calls are filtered like any other.

**YSF TX (menu 653).** The mode of your YSF transmissions: `DN` (V/D mode 2, default) or `VW` (voice FR mode, wide). VW
uses P25's voice codec with twice the voice bits, so it sounds a little better, but it breaks up earlier on a weak signal, and not every
reflector or bridge passes it on. With VW the UR line reads `YSF VW`. Both modes are always received.

**Position TX (menu 654).** `On`: your YSF calls in DN and your M17 calls carry your position, and it follows your DMR calls (below). `Off`
(default): nothing is sent. **Everybody on the reflector can then see where you are, and gateways may pass the position on to APRS maps.** It is
the position you chose in 401 My Position: the GPS (needs 400 Built-in GPS on and a fix) or one of the five stored ones; 402
Position Ambiguity hides its last digits here too. It is read when you press PTT and stays the same for that call. As in D-STAR, it is
the radio's last GPS fix: while 404 Battery Saver has the GPS asleep, it can be a few minutes old. VW calls carry none. The M17 record is the one of the current M17 specification (2.0); a hotspot's M17Gateway that still reads the older
layout would report a wrong place if its APRS option is on.

In **DMR** the position goes out as a short data call (Motorola LRRP) right after you release PTT, on the same slot, at most every 5
minutes. The radio stays on air about 1.4 s longer for it. The data call goes to BrandMeister's APRS gateway, the private ID `<country code>999` of your DMR ID
(`262999` for a German one). BrandMeister puts it on APRS under your callsign, with the SSID, symbol and comment from your
SelfCare profile. Other networks have no such service that we know of; there it stays without effect.
**655 DMR APRS ID** sets another destination: `Auto` (default) is the ID above, or type the ID of the gateway to use. ENT on an
empty field goes back to `Auto`. The format stays the same (LRRP).

654 has these values:

| 654 | Position over DMR | with YSF (DN) and M17 calls |
|---|---|---|
| `Off` (default) | never | no |
| `Manual` | only when you press [BCN] | no |
| `On` | behind your calls, and with [BCN] | yes |
| `1 min` … `60 min` | as `On`, and by itself every 1, 5, 10, 20, 30 or 60 minutes | yes |

**[BCN] key:** with 654 not `Off` and the operating band on a DMR channel, [BCN] sends the position at once, without a call. A deny beep
means that it did not go out: no position (no GPS fix), no free channel for 10 seconds, a change of channel meanwhile, or no answer from the repeater. If you talk at that moment, it
goes out with or after your call. In
all other cases [BCN] is the APRS beacon key as before; with APRS on the other band, press A/B first to get to it.

**With an interval the radio transmits by itself**, about 2 s each time, while its operating band is on a DMR channel: the first
time a minute after you go to the channel, not while somebody talks on your slot, and only once per interval even if nobody
answers. A report sent behind a call or with [BCN] counts too. `1 min` is meant for being on the move with your own hotspot: it costs battery.
With an open squelch (level 0) none is sent. Don't use it on a shared repeater, see the warning under
[Transmit](#transmit-put-the-band-in-dv-mode-and-set-the-ur-call). The intervals can only be set in the radio's menu; the codeplug editor shows
them as `On`. Positions of others are not decoded.

**Text messages over DMR.** On a DMR channel (DV or DR with a DMR target in UR), write an APRS message to `DM` and the DMR ID, for example
`DM2631234`; Reply on a received text does the same. It goes to that radio as a private data call on the channel's slot, in the
format BrandMeister's text service and MOTOTRBO radios use (Motorola TMS), with up to 67 characters. The other side confirms it; without an
answer the radio sends it up to 4 times (2 if no repeater answers the wake-up), then gives the deny beep and a pop-up `Not delivered`. While a call is running on your
timeslot it waits for a pause, up to 2 minutes, and goes out by itself (a call on the other timeslot doesn't matter). A pop-up says
`Waits: channel in use.`, and `Delivered.` once it is through. Over a network,
`Delivered.` can mean that the network has taken the text, not that the other radio has received it. Only one text can be on its way: Send or Re-TX of the same one shows
`Already on its way.` and doesn't send it twice, another one is refused with the deny beep. After a change of channel or mode it waits 2 seconds before it sends there. The list marks the message
as sent (`*`) from the start.
- **BrandMeister:** `DM262993` is its text service; it answers, for example, to the text `echo`. Set your SMS options in
  SelfCare. Which services exist depends on the network.
- **Receiving:** texts to your DMR ID (993) come into the message list, with pop-up and beep, sender `DM<ID>`. Texts longer than
  a list entry come as several (`1/2 …`); at most 160 characters are kept, and a text that was cut ends in `...`. Besides TMS the radio reads the ETSI formats (IP text on port 5016, short
  data). Umlauts are written out (`ä` as `ae`), other special characters as `?`.
- **The radio confirms every text to your ID by itself, so it transmits briefly without PTT**, on the operating band only. A
  text heard on the other band is shown, but not confirmed. With the battery saver (menu 920) the radio can sleep through a text;
  the network usually sends it again.
- It does not answer requests for your position or any other remote request, and takes no texts to talk groups. Not
  available in MMDVM terminal and hotspot mode.

**Sending a page.** Write an APRS message to `PG` and the RIC (for example `PG208`), or press Reply on a received
page. A letter behind the RIC selects the **sub-RIC** (`PG208B`; A to D, none = D). With a 7-digit RIC leave out the G
(`P1234567B`): the field holds 9 characters. Write a one-digit RIC with a zero (`PG05B`), as `PG5B` is a Dutch callsign. Received pages show their sender the same way, so Reply
answers on the same sub-RIC. Many pagers, and this radio, read sub-RIC A as digits only; text sent to it is unreadable
there. A page received on A therefore shows no letter, and Reply goes to D. The letter `N` (`PG208N`) sends a **numeric
page** on A, for pagers that read A as digits: only digits, spaces, `-`, `(` and `)`, without your callsign; other text is
refused with the deny beep. The letter `T` (`PG208T`) sends a **tone-only page**: the text is `A`, `B`, `C` or `D` and picks
the sub-RIC, so the pager's tone. A tone-only page to your own RIC (995) shows as `(tone B) 24.12. 13:45:10`; others are ignored, as
noise can look like one. The page goes out once as an alphanumeric POCSAG page, not as APRS, on the band the last page came in on (its
current frequency; before any page was received since power-on, the operating band if it is in FM, else the
other band). If that is not the operating band, the radio
switches to it for the page and back afterwards. The band must be in FM or NFM; an NFM band in VFO mode goes to FM
for the page (full deviation) and back to NFM afterwards. The list shows the message as sent; there
are no APRS retries, and Re-send pages again.
- **660 Pager TX Rate**: 512, 1200 (default) or 2400 bit/s;
- **661 Pager TX Call**: `On` (default) puts your APRS callsign (without SSID) in front, `DL1ABC: text`; `Off` sends the bare
  text, for example a command to a paging receiver.

A deny beep means it was not sent: the band is not FM, the radio is in MMDVM terminal or hotspot mode, it is
transmitting, or the transmitter did not key. Umlauts are sent as German pagers show them (`ä` as `{` …); for the
same reason a German pager shows `@` as `§`, as with DAPNET.

**Pager RX, rubrics and clock (Menu → Digital → Pager, Rubrics).**
- **662 Pager RX**: `On` (default) decodes pages on every FM channel and VFO; `Off` decodes none; `Named` only on FM
  memory channels whose name starts with `PG` or `POCSAG`; `Monitor` as `On`, and the pages to other RICs and
  the news of rubrics you have not selected (at most twice per text) pop up too, marked `oM` (other message; yours are `nM`), without a beep and
  without an entry in the message list. In every setting but `Off`, pages to your RIC (995) and the news of the selected
  rubrics (670–679) reach the message list. Without a RIC in 995, `On` takes
  every page as yours and `Monitor` every page as another's. The message list holds 100 entries, and a full list takes
  nothing new while its oldest entry is unread (stock behaviour; sent pages are then missing from it too). The
  pop-up then says `(list full)`, or tells you after sending: read or delete old entries. Every page is still written to `PAGES.CSV`; a page you sent is there too, with the type `sent`.
  Rubric news are written there decoded and in full, as `rubric/slot: text` (`28/3: DARC: …`), rubric names as `28: name`.
- **POC icon:** once a page is received on an FM or NFM channel, it shows POC in place of FM until you change the frequency.
  Signals received there are not written to the radio's QSO log (180) then; the pages are in `PAGES.CSV`.
- **670–679 Rubric 1–10**: `Off` or a DAPNET rubric. The radio learns the rubric names that DAPNET sends (RIC 4512);
  these menus list only rubrics whose name it has heard, for example `41 DX-Info` (the names are
  kept on the SD card; without a card only those of the selected rubrics survive power-off). The list's sender column shows 9
  characters of the name. A selected rubric's news (RIC 4520)
  appear in the message list with the rubric name as sender and the text `41/3: …` (rubric 41, news slot 3 of 1–10). The same
  news again adds nothing; a new text on a slot replaces that slot's entry (it moves to the top), with pop-up and beep.
- **663 Pager Clock**: `On` sets the radio's date and time from DAPNET's time page (RIC 2504), converted to local
  time with the radio's Time Zone setting. `Off` by default.

**Pager hotspot: POCSAG in the MMDVM hotspot mode.** With menu 997 on `Hotspot` the radio is also a DAPNET
transmitter: [MMDVMHost](https://github.com/g4klx/MMDVMHost) with `[POCSAG] Enable=1`, `[POCSAG Network] Enable=1` and
a POCSAG `Frequency`, plus [DAPNETGateway](https://github.com/g4klx/DAPNETGateway) logged in to DAPNET, send pages to
the radio over USB (MMDVM `0x50`). There is no separate switch: with POCSAG off in MMDVMHost, or 997 not on
`Hotspot`, the radio sends no pages. (UniPager's MMDVM type needs the DAPNET v2 core on AMPRNet.) Pages go out
at 1200 bit/s on band A, the hotspot's RF side:

- In VFO mode the radio tunes band A to the POCSAG frequency, in FM (from DV or NFM: POCSAG wants the full
  deviation), with tone, CTCSS, DCS, cross tone, repeater shift and reverse off. After the burst (MMDVMHost ends
  POCSAG mode, or 10 s without pages) band A goes back to what it was, so the D-STAR hotspot listens again. Both
  frequencies must be in the same band range (430–440 MHz). On a memory channel or CALL an FM / NFM channel is used
  as it is; a DV memory channel takes no pages. Band A must be the PTT band: with band B selected the radio takes no
  pages.
- Pages wait in an 8-batch buffer (about 3.6 s of air time); a transmission ends about 0.9 s after the host's last
  data.
- Low power and a long time-out timer (TOT) are advised. A transmission the TOT or your PTT ends goes on with the
  next key-up (the last second before the cut may be lost).

**D-STAR on both bands.** Put band A and band B in DV with [MODE] (or one of them in DR): each band decodes
D-STAR on its own and both voices play together. PTT transmits on the operating band. A band whose UR is one of
our mode targets (for example `TG91`) listens for that mode instead.

### Transmit: put the band in DV mode and set the UR call

| UR call | Transmits |
|---|---|
| `TG91`, `T91` | DMR group call to TG 91 (timeslot 2) |
| `TG91/1` | the same on timeslot 1 |
| `PC9990`, `P3100000` | DMR private call (9990 = BrandMeister parrot) |
| `YSF`, `YSF12` | YSF, DG-ID 0 / 12, in DN or VW (menu 653); source = your D-STAR MY callsign |
| `NX202`, `NX202/5` | NXDN talk group 202 (RAN 1 by default, here 5) |
| `N26363/6` | the same; `N` for `NX` makes room for a long talk group with a RAN |
| `NX26363`, memory name `ECHO RAN26` | a two-digit RAN that still does not fit: a word in the name |
| `NXPC4128`, `NXP41280` | NXDN unit call |
| `M17ECHO`, `M17672E` | M17 to the gateway echo / reflector M17-672 E. A bare `M17` never transmits. |
| `M17BERT` | M17 bit error test signal (no voice), as long as PTT is held |
| `P2510` | P25 group call to talkgroup 10 (shown as `P25 TG10`; TG 10 = the gateway's parrot); source = your DMR ID |
| `U3100000` | P25 unit call to ID 3100000 (shown as `P25 U3100000`) |
| anything else | D-STAR (stock) |

The UR line then shows the target, for example `DMR TG91 TS2` or a talkgroup name from the SD card. Set your IDs
under **Menu → Configuration → System**:
- **992 DMR Color Code**: 0 to 15, 1 by default; see [DMR color code](#dmr-color-code-and-the-codeplug);
- **993 DMR ID**: your own ID from [RadioID.net](https://radioid.net). DMR and P25 need it: without one, PTT sends D-STAR;
- **994 NXDN ID**;
- **995 Pager RIC**: pages to this RIC are yours; 0 takes every page as yours (see menu 662 Pager RX);
- **996 Frequency Trim**: see [Known issues](#known-issues);
- **997 MMDVM**: **Off** (the default), **Terminal** (see
  [MMDVM terminal mode](#mmdvm-terminal-mode-bluedv-mmdvmhost)) or **Hotspot** (see
  [MMDVM hotspot mode](#mmdvm-hotspot-mode));
- **998 P25 NAC**: **Auto** (the default) or a fixed NAC; see [Known issues](#known-issues).

#### DMR color code and the codeplug

A DMR repeater or hotspot ignores a call with the wrong color code, and the radio stays silent for a signal with the
wrong one, as other DMR radios do. There are two ways to set it:
- **Menu 992 DMR Color Code** is the radio-wide setting. It applies wherever the channel has none of its own.
- **In the memory name**, for one channel: write `CC` and the number as a separate word. `TS1` or `TS2` sets the
  timeslot the same way, which helps with 7-digit IDs that leave no room for `/1` in the UR call.

The [codeplug editor](#codeplug-editor) has fields for both and writes the name and UR call for you. They are ordinary parts
of a memory channel, so other programs such as MCP-D74 should be able to edit them too (not tested). This is what the radio
makes of them:

| Memory name | UR call | Result |
|---|---|---|
| `CITY RPT CC7` | `TG91` | TG 91, timeslot 2, color code 7 |
| `LOCAL CC3 TS1` | `T3100123` | TG 3100123, timeslot 1, color code 3 |
| `HOTSPOT` | `TG91/1` | TG 91, timeslot 1, color code from menu 992 |
| `DMR CC7 RPT` (FM channel) | none | receives DMR with color code 7 |

A `/1` or `/2` in the UR call takes precedence over the name. The UR line shows the color code when it is not 1, for
example `TG92 TS2 CC7`. In MMDVM terminal mode the host's color code is used.

> **Upgrading from V0.05b or earlier:** those versions always transmitted on color code 1 and played DMR with any color
> code. If your repeater or hotspot uses another one, set it, or the radio will stay silent on it.

**Starting a DMR call: just press PTT and hold it.** On a channel with a transmit shift, the D74 "walks the repeater" like a
commercial DMR radio:
1. It sends a short wake-up.
2. It drops back to receive while you keep holding PTT, and listens for the hotspot's downlink.
3. When the hotspot answers, it keys up again by itself and sends the call, timed to the downlink.

When the hotspot answers you hear a short **talk-permit beep** and the radio keys up again, under 1 s after you
press PTT: start talking then.
If nothing answers, it wakes the hotspot again, up to 6 tries, then gives up with a **deny beep**. A duplex hotspot (two antennas or two
radio chips, like the MMDVM Dual Hat) or a repeater answers every time. A **simplex** hotspot never transmits
while it receives, and neither does another radio, so the walk can't hear them. A channel **without a transmit shift** is
therefore simplex: the D74 sends one long blind wake-up and the call in a single transmission. There is nothing to set.
A simplex hotspot must receive and send on the same frequency; with two different ones the D74 takes it for a duplex
hotspot, and the call ends with the deny beep.

**To hear the talk-permit and deny beeps, turn the radio's beeps on:** menu **914 Beep** = On, and set
menu **915 Beep Volume** high enough to hear (level 1 is easy to miss). With Beep off the walk still works, but
silently: wait for the TX indicator before you talk. The display stays lit for the whole digital transmission.

> **Do not transmit DMR on a shared two-slot repeater.** The D74 keeps its carrier on for the whole transmission, also during the
> other timeslot, where a DMR radio has to switch its transmitter off (ETSI TS 102 361-1, 10.2.3.1.1). It can block whoever talks
> there. The timing inside our own slot has only been set against a hotspot. Your own hotspot, as long as nobody else transmits
> to it, and direct calls between radios are fine. So is listening to a repeater.
> Texts and positions count too: with a DMR ID set (menu 993) the radio confirms every text to that ID by itself, without PTT. To only
> listen to a repeater, take the ID out and set menu **110 TX Inhibit** = On: without an ID, PTT still sends, as D-STAR.

For testing, use parrots (DMR 9990 private call, YSF parrot, NXDN TG 10, M17 echo, P25 TG 10) rather than live talkgroups.

**M17.** An encrypted call or a data transmission stays muted and shows `M17 ENC` or `M17 DATA`.

- **Channel Access Number.** A memory name with the word `CAN` and a number from 0 to 15, such as `DB0XYZ CAN5`, transmits with that number
  and plays only calls that carry it; the others are shown, not played. Without the word the radio sends CAN 0 and plays every CAN, as before.
- **Text messages (M17 Packet Mode, SMS).** On an M17 channel, write an APRS message to `M17` (to the channel's destination) or to `M17` and
  a callsign of up to 6 characters, such as `M17DL1ABC`. It goes out once as one packet. M17 has no confirmation, so `Delivered.` only means
  that it was sent. On any other channel, or while the channel is busy, it is refused with the deny beep. Received texts to your MY
  callsign or to `@ALL` come into the message list with pop-up and beep, sender `M17` and the callsign; texts to others only show a pop-up.
  At most 248 characters are kept (a cut text ends in ` >>`), umlauts are written out, other special characters become `?`.
  Other packet types (APRS, IP, raw) are not shown.
- **A call's text** (the text in a voice call's META field) is shown in the call's line, the first 20 characters. We don't send one.
- **The caller's position** (a position in a voice call's META field): the call's line shows its locator, and with a position of
  your own (GPS fix or a stored My Position, menus 400 and 401) how far away it is and in which of eight directions, such as
  `JO62QM 249km E`. A text in the same call comes first. Up to 1000 km the distance is within 1 %, the direction is that on a flat map.
- **Bit error test.** UR `M17BERT` and PTT sends the specification's BERT signal for another receiver to count on. The radio can't
  receive BERT itself.
- **Not there:** receiving BERT, digital signatures, encryption, the 1600 bit/s voice-and-data mode (shown as
  `M17 DATA`, not played).

None of this has been tried on a radio yet.

**P25.** Set UR to `P25` plus a talkgroup number, such as `P2510`, or name an FM memory channel `P25…` (receive only).
The radio then decodes P25 Phase 1 voice from any NAC, and shows the caller (P25 IDs on the hotspot networks are DMR
IDs, so names come from `DMR.DB`) and the talkgroup. Encrypted calls are detected and stay muted. PTT sends a P25
group call to that talkgroup with your **DMR ID** (menu 993) as the source and the NAC from menu 998; with no DMR ID set, PTT
sends ordinary D-STAR. `P25…` UR calls
take precedence over the DMR private-call form `P…`: to make a DMR private call to an ID that starts with 25,
write it as `PC25…`.

### MMDVM terminal mode (BlueDV, MMDVMHost)

The D74 can be the "modem" of a reflector client on a PC or phone, with no
hotspot and no RF. D-STAR works with any of the clients below. DMR, YSF, P25 and NXDN need a host that sends MMDVM frames for
those modes, such as MMDVMHost; put the band in DV and set the UR call to the mode's target (`YSF`, `P2510`, `TG91`…):

1. Set **Menu → Configuration → System → 997 MMDVM** to **Terminal**. A DV or DR band's UR line then
   reads **MMDVM TERMINAL** (see [Screenshots](#screenshots)).
2. Connect the host to the radio's USB port or over Bluetooth:
   - **BlueDV Connect** (Android): turn on the radio's Bluetooth (menu 930), pair the tablet or phone, and connect
     to the TH-D74 in the app. The Frequency setting doesn't matter;
   - **DroidStar** (macOS, Linux, Windows): choose the radio's serial port as the MMDVM modem;
   - MMDVMHost / Pi-Star (D-Star only) works the same way;
   - BlueDV for Windows ([SERIAL] + [DSTAR], Enable DTR) should work the same way, but is untested.
3. Link the host to a reflector. Calls from it play on **band A** (put it in DV or DR) at your volume, with the
   caller pop-up and RX history, as if received over the air.
4. **Press PTT on a DV/DR band to talk:** the radio runs its D-STAR encoder and sends your voice to the host, with
   your MY call, suffix and UR call, addressed DIRECT (the host routes it to its reflector). **The transmitter stays
   off.** The radio's TX indicator may still show. The audio of the reflector plays on the **radio**, not the tablet.

FM key-ups transmit normally; only DV/DR key-ups go to the host. The CAT port keeps working
alongside (MMDVM frames and CAT commands share it). Set 997 back to Off for normal over-the-air
D-STAR and our digital modes.

0xD74's tests: through the REF001 E echo with **BlueDV Connect** on an Android tablet (Bluetooth) and **DroidStar** on macOS
(USB): the key-up reached the reflector with the transmitter off and the echo played back on band A. The no-RF key-up was also verified with a hotspot log and a HackRF
scan (`tools/rf_power.py`); `tools/mmdvm_test.py` checks the protocol. Tips:
- On macOS pick the `cu.usbmodem…` port, not `tty.usbmodem…`. DroidStar keeps the port open after Disconnect:
  quit and restart it instead of reconnecting.
- A DPlus (REF) reflector answers **BUSY** to a second link with the same callsign from the same internet address,
  for example while your hotspot is linked to it. DroidStar then sends headers with blank RPT1/RPT2 and nothing
  comes back. Unlink the hotspot first, or use another reflector.
- BlueDV for iPad/Mac can't reach the D74 (it only sees Bluetooth LE devices), and macOS drops the D74's Bluetooth
  serial link whenever a program closes the port: on a Mac, use USB.

### MMDVM hotspot mode

In hotspot mode the D74 is the **radio of a D-STAR hotspot**. The host (MMDVMHost and a D-STAR gateway, as on
Pi-Star or WPSD) handles the network side, as it would with an MMDVM hotspot board. The D74 transmits what the host
sends and passes on what it hears, all on band A's frequency.

1. Set **Menu → Configuration → System → 997 MMDVM** to **Hotspot**.
2. Put **band A in DV mode** (not DR) on the hotspot frequency. Use a simplex frequency for a normal hotspot, or set a
   shift/offset if the other radios listen and talk on different frequencies. Keep band A as the operating (PTT)
   band. Band A's UR line then reads **MMDVM HOTSPOT** (see [Screenshots](#screenshots)).
3. **Before the first use, set the time-out timer** (menu **111 Time-out Timer**; 3 min matches MMDVMHost's own
   limit). **Turn off anything that transmits on its own:** DV auto reply, D-PRS / APRS beacons, VOX.
4. Connect the host to the radio's USB port (or Bluetooth serial) as an **MMDVM modem**. In MMDVMHost (`MMDVM.ini`):
   - `[Modem]`: `Protocol=uart`, `UARTPort=` the radio's serial port (`/dev/ttyACM0` on a Raspberry Pi), speed 115200;
   - enable **D-Star only** (`[D-Star] Enable=1`, every other mode `Enable=0`, except
     POCSAG for the [pager hotspot](#receive-each-channel-monitors-what-it-is-for));
   - `[General] Duplex=0` for a simplex hotspot;
   - the frequencies are ignored: band A's frequency is used.
5. Link the gateway to a reflector as usual.

What happens then:
- **A call from the host keys band A up by itself.** The radio sends the host's header (MY, UR, RPT1/RPT2 as the
  host made them), voice and slow data (messages, D-PRS), and releases right after the last frame. Every stock
  transmit check still applies: band edges, TX inhibit, key lock and the time-out timer. Your own TX message and GPS
  data are left out of host calls.
- **A host call is refused** while band A is not in DV, band B is the operating band, or you hold PTT. If you press
  PTT during a host call the host keeps the transmitter until you let go, and your release ends the call. If the host
  goes silent for 1 s, the call ends.
- **D-STAR heard on band A goes to the host** with its header, voice, slow data and end, and also plays on the
  radio's speaker.
- **Your own PTT works normally** and transmits with your own settings: only host calls use the host's header.

You are the licensee of an unattended transmitter: follow your country's rules for hotspots (frequency, ID,
control), and pick a frequency your band plan sets aside for simplex digital or hotspots, not a repeater input.

**0xD74's tests**, with `tools/mmdvm_test.py` as the host and a Pi-Star duplex hotspot as the "other radio", through the
REF001 E echo:
- the Pi-Star decoded the D74's host-keyed transmission (header, 4.8 s of voice, BER 0.1%);
- the echo came back on band A and reached the host intact (audio level matched the original second by second);
- a 20-character slow-data message made the full round trip.

Your own DV/FM key-ups and terminal mode (transmitter off) were re-checked as unchanged. Try it yourself:

```bash
# band A in DV on the hotspot's input; MY/RPT1/RPT2 from a Pi-Star's config (read over ssh, never printed)
.venv/bin/python tools/mmdvm_test.py --hot --play voice.bin --mmdvm-order --pistar pi-star@pi-star.local \
    --msg "Hotspot test" --listen 20 --save echo.bin
```

### Codeplug editor

Kenwood's MCP-D74 and other programs see a P25 or DMR channel as just "DV" with an odd UR call. Kenwouldn't has its own
editor: one file, **`kenwouldnt-editor.html`**, in [editor/web/](editor/web/). (The one attached to 0xD74's releases is the original, without this
fork's corrections.) Download it and open it with a double click in **Chrome or Edge** on a desktop computer
(Windows, macOS, Linux). Nothing else is needed: no Python, no server, and an internet connection only to download the
talkgroup and callsign lists. It reaches the radio
with the browser's Web Serial; Firefox, Safari and phones have none, and there it can only open and save codeplug files.

1. Connect the radio with USB, turn it on normally, and choose **Read radio** (about 8 seconds). The first time the
   browser asks which device to use: choose the TH-D74.
2. Edit on the tabs. Each mode shows only the fields it needs, and the editor refuses anything the radio would not
   understand, such as a name with no room left for its `CC7`.
3. Choose **Write to radio**. It lists everything that will change and asks first. The radio restarts when it is done.

| Tab | What you edit |
|---|---|
| Channels | Memories 0 to 999, every mode |
| Scan & call | Program scan limits L0/U0 to L49/U49, the priority channel, the six call channels and their names |
| Groups | The 30 memory group names |
| My D-STAR | Your MY callsigns and TX messages, and which one is in use |
| Callsign list | Reflectors and stations to call (UR calls), in the radio's order: add, edit, move, delete |
| Repeater list | The D-STAR repeater list used in DR mode, with search, and the names it is grouped by |
| APRS | User phrases and status texts |
| DTMF | DTMF and EchoLink memories |
| FM radio | The 10 FM broadcast memories |
| Settings | Every menu setting by its menu number, with the radio's own choices, this firmware's included |

**Names for the SD card.** This button needs no codeplug. It downloads BrandMeister's talkgroup names, turns RadioID.net's
`user.csv` (DMR and P25) and `nxdn.csv` (NXDN) into the radio's format, and copies them to the microSD card: set menu 980 to **Mass Storage** and connect USB,
or put the card into the computer. Choose the card or drag its icon onto the page. RadioID.net does not let other web pages load its lists, so you download those files with
the links and choose them.

**What it does to your radio.** It writes through the radio's own PC programming mode. Before writing it saves a backup
of what it read: the browser keeps the last 10 (button **Backups**, where each can be restored, downloaded or deleted). It writes only the bytes you changed, and only if the radio still holds what was read there.
Channels and the two D-STAR lists must be exactly as read, or nothing is written: read again, and the editor keeps your
edits, of every kind. If the radio changed the same thing meanwhile, or an edit no longer fits, it says so. After writing it reads everything back.

The repeater and callsign lists are linked lists; the radio shows no repeaters, or erases the callsign list, if their
links run in a loop or out of the list. The editor checks both before every write and refuses to write lists the radio would reject.
It writes them in an order that keeps them readable after every block. If a write breaks off (cable, battery), at most the
entry being moved is missing for the time being: with the page still open, read again, and write again to finish. A list that the write
touched then counts as it is in the page: what you changed in it on the radio since shows up in the list of changes. Otherwise
restore the backup.

**Restoring a backup.** Read the radio, then choose **Backups** and **Restore**, or **Restore from a file** for a codeplug you
saved. The differences become changes like your own: look through them, undo what you don't want, and write. Channels,
groups, lists and settings come back. The editor names what it does not take over, such as a frequency
out of range or an interval in menu 654. Everything the editor does not edit stays as it is. A *Digital TX Trim* in Hz from V2.15 or
before is not taken over: menu 996 shows it as 0.

It never writes the calibration, the factory data, Bluetooth pairings or the radio's logs.

Lengths, characters and choices are the firmware's own, read from its editors and run in an emulator.

**D-STAR channels** can go **through a repeater or hotspot** (the radio's DR mode, with RPT1 and RPT2) or **direct**. A
repeater or a duplex hotspot ignores a direct call; Pi-Star then logs "non repeater RF header received".

**Limits for now**
- Not yet editable: the 100 position memories, My Position 1 to 5 and APRS object details, voice message slots, the
  secret access code, the time zone and group link.
- The weather channels are shown only. The repeater list has no CSV import or export yet.
- It opens its own files only, not MCP-D74's `.d74` files, and it writes only changes to what it has just read from the
  radio. A restored backup covers what the editor can edit, not the position memories, Bluetooth pairings and the like: keep
  a copy of your radio's data made with MCP-D74 or the SD card export too.
- 0xD74's editor was tested in Chrome on macOS. This fork's changes have been tested against a simulated radio only: before the first write,
  save your data with MCP-D74 as well. Edge, and Linux and Windows, should work.

Everything stays in the page: the codeplug is not sent anywhere. Codeplug files and backups contain your callsign and
IDs, so be careful who you share them with.

### APRS digipeater

A standalone digipeater, in **Menu → APRS → Digipeater (590–598)**. It relays APRS packets heard on the APRS
data band while the TNC is in APRS mode (not KISS), and it works with the stock APRS functions: beacons, messages and
the station list carry on as before.

| Menu | Setting | Default | What it does |
|---|---|---|---|
| 590 | Digipeat(MyCall) | Off | Relays a packet addressed through your callsign (the APRS My Callsign, with its SSID). |
| 591 | UIcheck | 28 sec | Does not relay the same packet (same source and text) again within this time. 0 turns the check off. Digipeat(MyCall) skips it. |
| 592 | UIdigipeat | Off | Relays a packet whose next hop is one of the 593 aliases, and puts your callsign in its place. |
| 593 | UIdigi Aliases | empty | Up to four aliases, comma separated, each with its exact SSID: `WIDE1-1` matches WIDE1-1 only. |
| 594 | UIflood | Off | Relays flood paths such as `CA3-3` and counts the hops down. |
| 595 | UIflood Alias | empty | The flood name without a number, such as `CA`. |
| 596 | UIfloodSubstitution | First | **First**: adds your callsign on the first hop only. **ID**: on every hop. **NOID**: never. |
| 597 | UItrace | Off | Relays `WIDEn-N` paths, counts the hops down and adds your callsign each time, so the path shows the route. |
| 598 | UItrace Alias | TEMP | The trace name without a number, such as `WIDE`. |

For a fill-in digipeater, set 592 On and 593 to `WIDE1-1`. For a wide-area one, also set 597 On and 598 to `WIDE`.
When more than one matches, they are tried in this order: Digipeat(MyCall), UIdigipeat,
UIflood, UItrace.

To type the aliases: the keypad enters letters and digits, **[#]** types `-`, and **[A/B]** deletes a character.

**How it relays.** A packet waits until the channel is clear and the radio is not transmitting, then goes out like a
stock beacon: on the APRS data band, with the stock TX delay, DCD sense and power. It is dropped if it has waited 30
seconds, or if another digipeater relays it first. The radio never relays its own packets, or a packet that already
went through it.

**0xD74's tests** on the air, with packets from a HackRF: a `WIDE1-1,WIDE2-1` packet relayed by UIdigipeat, a `WIDE2-2` packet by
UItrace, and a repeat of the same packet held back by UIcheck. Digipeat(MyCall), UIflood and the UIcheck timer are
tested by the host tests (`src/test/digi_test.c`), not yet on the air.

### SD card (optional)

Files live in `/KENWOOD/TH-D74/KENWOULDNT/` on the radio's microSD (from K1.0). What is missing there is read from `0XD74/`, the folder of earlier
versions. The radio never changes that one, so an earlier version still finds its files; `LASTHEARD.CSV` and `PAGES.CSV` begin anew in the
new folder. When you copy names with the codeplug editor, it also takes over every file that only the old folder has:
- `DMR.DB`: DMR ID → callsign/name, from RadioID.net's public list (also for P25). A DMR caller who sends a talker alias
  (or whose network or hotspot adds one) is shown by name without it, a second or so into the call;
- `NXDN.DB`: the same for NXDN IDs;
- `TGS.DB`: talkgroup names, from BrandMeister. The [codeplug editor](#codeplug-editor) makes all three and copies them to the
  card: button **Names for the SD card**. (On the command line: `tools/dmrdb.py`, with `--nxdn` or `--tg` for the other two);
- `LASTHEARD.CSV` and `PAGES.CSV`: written by the radio;
- `RUBRICS.TXT`: the DAPNET rubric names heard, written and read by the radio;
- `CRASH.LOG`: only with a crash-log build (`make CRASHLOG=1`): what ran before each reset.

### Hotspot notes

0xD74's tests, with a duplex and a simplex MMDVM hotspot; this fork has only used DMR with a duplex one.
- **DMR:** used with a duplex and a simplex hotspot (BrandMeister), and for direct calls between radios.
- **NXDN:** needs a matching RAN.
- **M17:** needs an M17-capable stack, because upstream MMDVMHost dropped M17. Examples: WPSD, or an M17 gateway.
- **P25:** enable P25 in the hotspot (Pi-Star: P25 Mode + P25 Network). The radio's NAC (menu 998) must match the
  hotspot's (default 293).
  The hotspot's ID must be your DMR ID (Pi-Star's SelfOnly). The radio decodes any NAC. The gateway's parrot is
  talkgroup 10. Tested: BER 0.4% into an MMDVM duplex hotspot.
- **POCSAG:** pages come from DAPNET through the hotspot, usually on 439.9875 MHz.
- **Bit errors only while the charger is connected:** in a test on one radio, DMR calls sent with the charger connected had short blocks of bit errors, and
  the display flickered at high power; on the battery alone both were gone. If
  a hotspot shows a high BER, try it without the charger first.

## Install

You need:
- your TH-D74 with a charged battery, and a USB **data** cable;
- a copy of Kenwood's **TH-D74 V1.11** updater (`TH-D74_V111_E.zip` or `TH-D74_V111_e.exe`). Kenwood no longer offers it and
  it can't be included here, so you have to find one yourself. The installer refuses a wrong or changed file;
- Python 3.9 or newer;
- **[Docker](https://www.docker.com/products/docker-desktop/)**, running, with about 4 GB of free disk space, and an internet
  connection: Kenwouldn't is [not offered as a finished firmware](#important), your computer builds it.

1. Save your memories (MCP-D74, or the SD card export).
2. [Download Kenwouldn't](https://github.com/UnImAtrIXzEr0/kenwouldnt/archive/refs/heads/main.zip) and unpack it. (The original is at
   [jcmerg/0xD74](https://github.com/jcmerg/0xD74).)
3. In a terminal window, in the unpacked folder, build the firmware:

```sh
python3 build.py
```

It fetches the compilers once (Arm's, and TI's after you accept TI's licence) and the codec xombe, each from its own project,
and builds both images. At the end it says whether they are identical to 0xD74 V2.15; those of this fork never are. On a Mac with an Apple chip
the compilers run in emulation, which takes much longer.

4. Connect the radio, turn it on normally, and install:

```sh
python3 install.py
```

It looks for the updater in this folder and in Downloads, or asks you to drag it into the window. Then it checks your radio,
tells you when to press what, and installs both parts. It takes about 3 minutes. If something is interrupted, run it again.

- **Back to Kenwood's firmware:** `python3 install.py --stock`
- **Try it without touching the radio:** `python3 install.py --check`
- The first run may download `pyserial`, Python's serial port library, into `.venv` in this folder.
- On Linux your user must be in the group that owns the port (`dialout` on Debian and Ubuntu), and `python3-venv` must be installed.
  Stop the modem manager for the installation (`sudo systemctl stop ModemManager`): it looks at every new port for some seconds.
- The radio must be on V1.11 (or any OpenD74, 0xD74 or Kenwouldn't version). The installer checks this.
- 0xD74's tests: a TH-D74E (and a TH-D74A for the OpenD74 base) from macOS, Linux and Windows (`py build.py`, `py install.py`). This fork:
  one TH-D74 from Linux. `--stock` on a real radio is untested.

The installer puts the result of your build (`build/kenwouldnt.patch`) into the stock firmware from your copy of the updater.

## Build

[`build.py`](#install) does all of this in docker. This section is for working on the code or the power-on logo.

The build runs on macOS and on Linux, including Ubuntu under Windows WSL. It needs:
- Python 3.12 or newer with a virtual environment;
- **TI's C6000 Code Generation Tools v8.5.0.LTS** for the DSP. The build accepts this version only: the code is laid
  out and checked for it. There is no GCC build for the DSP. The tools are free from
  ti.com (search for "C6000 code generation tools"), under TI's own license: they are not included here. Their
  programs are Linux x86-64 binaries, so the build runs them in **docker** (`debian:bookworm-slim`);
- `arm-none-eabi-gcc` for the ARM side (Arm GNU Toolchain from developer.arm.com, tested: 14.2;
  `gcc-arm-none-eabi` on Ubuntu).

```sh
python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
python3 src/vocoder/fetch_xombe.py     # the codec: pinned release + 0xD74's changes (xombe.diff), checked by checksum
```

Get a copy of Kenwood's **TH-D74 V1.11** updater (`TH-D74_V111_e.exe`, see [Install](#install)) and extract its segments:

```sh
.venv/bin/python tools/thd74fw.py extract TH-D74_V111_E/TH-D74_V111_e.exe re/v111
```

Install the TI tools once (their Linux installer, e.g. in docker or on any x86-64 Linux) and note the folder that holds
`bin/cl6x`. Then either:

```sh
make dsp TI_CGT=/path/to/ti-cgt-c6000_8.5.0.LTS    # docker on this machine (on an Apple Silicon Mac it emulates x86: slow)
make dsp DSP_HOST=user@x86-linux-host             # or on an x86-64 Linux machine with docker, over ssh (fast)
```

For `DSP_HOST`, copy the tools there once to `~/kenwouldnt/ti` (the folder holding `bin/cl6x`); `src/` is synced to
`~/kenwouldnt/src` on each build and the result copied back (`src/dsp/Makefile`).

After each link `tools/l1p_check.py` (run by `make dsp`) lists every vocoder function that shares L1 program-cache lines with a function
it calls. The C674x's L1P is direct-mapped: when such a call sits in a loop, every call misses, and the caller runs up
to 3x slower. A list entry for a call made once per step is harmless; one inside a loop stops the build. Then put caller and callee
side by side in `src/dsp/link.cmd` (as the ones there), or inline the callee.

Then build both images:

```sh
make TI_CGT=…   # -> build/kenwouldnt_dsp.bin (DSP, segment DATA_00E0) + build/kenwouldnt_fw.bin (ARM, FIRMWARE)
```

`make CRASHLOG=1 …` builds the crash-log variant: the DSP keeps a record of its last events (and the ARM its last
PTT steps) in memory that survives a reset; about 20 s after the next boot it is appended, with date and time, to
`/KENWOOD/TH-D74/KENWOULDNT/CRASH.LOG` on the microSD. It also has the development CAT commands (below).

The ARM adds its own CAT commands over USB. Every build has two read-only ones: `ZV` (version) and `ZR` (read memory),
which the codeplug editor and the installer use. `make DEBUG=1 …` and `make CRASHLOG=1 …` add the development
commands used by `tools/thd74dbg.py`: fast screenshots, memory writes, key presses and SD-card file access
(`src/arm/catext.c`). The release leaves them out.

The power-on logo defaults to `src/arm/boot_logo.png`. To use your own, give a 240 × 180 image (more than 256 colors are reduced
to 256):

```sh
make arm LOGO="--image /path/to/logo.png"   # preview: build/logo_full.png
make arm LOGO="--text N0CALL"                # text on white
make arm LOGO=                               # stock KENWOOD logo
```

## Flash

This is the manual way, for images you built yourself. Otherwise use the [installer](#install).

Kenwouldn't is **two firmware images, and you must flash both**:

| Image | Built as | Radio flash segment | What it contains |
|---|---|---|---|
| **DSP** | `build/kenwouldnt_dsp.bin` | `DATA_00E0` | demodulators, modulators and vocoders: DMR, YSF, NXDN, M17, P25, POCSAG |
| **ARM** | `build/kenwouldnt_fw.bin` | `FIRMWARE` | the user interface: caller ID, UR targets, receive modes, menus, SD services, logo, version |

The two work as a pair. With only the DSP flashed, the radio has no way to choose a mode or show a call. With only
the ARM flashed, there is nothing to decode or transmit the digital modes. Each image needs its own trip into
programming mode, with a power-cycle in between. The order doesn't matter.

### Enter firmware programming mode

1. Turn the radio **off** and connect it to the computer with a USB **data** cable.
2. Press and **hold PTT and the `1` key** together.
3. While still holding both, **turn the radio on**. Keep holding until the screen changes to the firmware
   programming screen (it shows **Current Version …**), then let go.

   If the radio boots normally instead, turn it off and try again.
4. Check that the computer sees it in programming mode:
   ```sh
   .venv/bin/python tools/thd74flash.py detect --port /dev/cu.usbmodemXXXX   # must print "mode: FWPROG"
   ```
   `PCRIG` means the radio is running normally: go back to step 1. The port is `/dev/cu.usbmodem…` on macOS
   (`ls /dev/cu.usbmodem*`) and usually `/dev/ttyACM0` on Linux. Under WSL, attach the radio to Linux with
   `usbipd` first; that path is untested.

### Flash both images

1. Enter programming mode (above), then flash the **DSP** image:
   ```sh
   make flash-dsp PORT=/dev/cu.usbmodemXXXX
   ```
   Type `FLASH MY RADIO` when asked. The tool erases, writes and has the radio verify the checksum. It ends with
   **FLASH COMPLETE**, or **FAILED** and the reason.
2. **Turn the radio off.** It stays in programming mode until you do; the bootloader shows its own
   "Information Completed" screen.
3. Enter programming mode again, then flash the **ARM** image:
   ```sh
   make flash-arm PORT=/dev/cu.usbmodemXXXX
   ```
4. Turn the radio off, then **on normally**. You should see the power-on logo (*Kenwouldn't. So we did.*), and
   **Menu → Configuration → System → 991 Version** should show **K1.0**.

Notes:
- **The bootloader is never touched.** The flasher refuses to write below flash `0x00200000`. Whatever goes wrong
  with an image, programming mode still works, so you can always flash again.
- **Interrupted flash** (cable pulled, battery flat): enter programming mode and flash the same image again.
- **Back to stock:** flash the extracted stock segments the same way, or run Kenwood's own updater. That should
  work on a radio running Kenwouldn't: the update protocol treats a different version as "update required". It has not
  been tried yet.
  ```sh
  .venv/bin/python tools/thd74flash.py flashseg --port … --segment DATA_00E0 --image re/v111/02_DATA_00E0_00e00000.bin --execute
  .venv/bin/python tools/thd74flash.py flashstock --port … --firmware re/v111/00_FIRMWARE_00200000.bin --execute
  ```
- **The version in programming mode** shows this firmware's version (K1.0). CAT `FV` keeps answering V1.11, so
  Kenwood's PC programming software still recognises the radio.

## Troubleshooting

| Symptom | What to check |
|---|---|
| `detect` reports `PCRIG` | The radio is running normally. Power off, then hold **PTT + 1** while powering on. |
| No `/dev/cu.usbmodem*` port | USB cable (data, not charge-only), the radio is powered on, and macOS USB permission prompts. |
| Flash fails part-way, or the radio does not answer | Turn the radio off, start it with **PTT + 1** again and repeat. Each flash needs a fresh start: programming mode accepts one connection per power-on. The bootloader is never touched. |
| The radio still looks stock after flashing | Both parts are needed. With only the DSP part, nothing visible changes. |
| Radio stuck at boot after a DSP flash | Flash the last good DSP image, or the stock `DATA_00E0`. Always build the DSP clean (`make dsp` does). |
| Digital channel stays silent | Memory name prefix or UR call (see [Using it](#using-it)); the hotspot mode is enabled; the color code (menu 992 or `CC7` in the name), RAN or CAN matches. |
| DMR key-ups wake the hotspot but no call follows | The channel's transmit shift: none for a simplex hotspot, the hotspot's or repeater's for a duplex one. Menu 996 Frequency Trim, the color code, and the link (see [Known issues](#known-issues)). |
| D-STAR: the hotspot ignores the call | The channel is direct (DV). Use DR mode, or set it in the [codeplug editor](#codeplug-editor) to go through a repeater or hotspot. |
| Two memories suddenly hold the same channel | [F] then [MR] stores the current channel into another memory. Press [MR] alone to recall one. |
| Hear noise on a digital channel | Another mode is on the frequency. Stock audio is muted only while a digital-only channel hears a signal we do not decode. |
| Pager messages do not pop up | Menu 995 Pager RIC must match the page's RIC (0 = every page), and 662 Pager RX must not be `Off` (with `Named` only on channels named `PG…` or `POCSAG…`). |
| Talkgroup or caller names missing | `DMR.DB` / `NXDN.DB` / `TGS.DB` in `/KENWOOD/TH-D74/KENWOULDNT/` on the microSD (codeplug editor: **Names for the SD card**). |

## Repository layout

```
Makefile                 top-level build / flash (tested settings)
src/                     receivers / transmitters (freestanding C, host + DSP):
                         dmr_*, ysf_*, nxdn_*, m17*, p25_*, pocsag_rx, pocsag_tx, golay24, k5 (Viterbi)
  dsp/                   DSP hook (hook.c), entry, linker script, image build
  arm/                   ARM patch: caller ID, UI, menus, SD services, logo, MMDVM modem / terminal mode,
                         APRS digipeater
  vocoder/               AMBE+2 and IMBE: xombe (MIT: AMBE+2 decoder and encoder), IMBE FEC and
                         dequantization (TIA-102.BABA; xombe synthesizes), IMBE encoder (re-quantizes xombe's voice model),
                         voice AGC; ti/: TI DSPLIB FFT and MATHLIB sines (BSD)
  codec2/                Codec2 3200 subset (LGPL-2.1) + staged decoder/encoder for the DSP
  test/                  host tests (some need reference clones under ref/, see src/test/Makefile)
build.py                 builds the firmware on your computer, in docker (docker/)
install.py               installer: Kenwood's updater + your build -> radio
firmware/                checksums of the released images (no compiled firmware)
editor/                  codeplug editor: web/ is the editor (browser, Web Serial); codeplug.py the format reference and tests
tools/                   flasher, firmware container, CAT / debug clients, patchers, signal tests
docs/images/             README screenshots
CHANGELOG.md             what changed in each version
```

## Credits and thanks

Kenwouldn't exists because others did the hard part and published it. Thank you. (Being named here does not mean that anybody has checked or
supports this fork.)

**The projects this is built on**
* **jcmerg**, [0xD74](https://github.com/jcmerg/0xD74): the direct basis. Nearly everything described here, from the receivers and
  transmitters to the text messages, the pager, the MMDVM modes and the editor in the browser, comes from there or was carried on there. Also the speech AGC
  (`src/vocoder/agc.c`), a port of the AGC in urfd-ng's tcd by the same author.
* **cspencer49519**, [OpenD74](https://github.com/cspencer49519/OpenD74) (commits by GraFfiX420): where it began. The way into the radio's
  DSP and user interface, the first digital modes, dual D-STAR, terminal and hotspot mode, the digipeater, the installer and the editor.

**Knowledge about the radio**
* **DD4CR**, [thd74](https://github.com/cr/thd74): the format of Kenwood's updater, and flashing.
* **swiftraccoon**, [thd75-fw](https://github.com/swiftraccoon/thd75-fw): the segment checksum and transfer settings the flasher follows.
* **LA3QMA**, [TH-D74-Kenwood](https://github.com/LA3QMA/TH-D74-Kenwood): the CAT command reference, and the helpers it thanks:
  WM8S, M1HOG, AG6IE, KK4VCZ and DG6OBE.
* **geepot**, [ghidra-c6000](https://github.com/geepot/ghidra-c6000): the Ghidra module for the DSP, credited by OpenD74.

**Voice codecs and signal processing**
* **x0rro**, [xombe](https://github.com/x0rro/xombe): the AMBE+2 decoder and encoder.
* **David Rowe** and the authors named in its files (Jean-Marc Valin, Jeroen Vreeken, Bruce Perens, danilo),
  [Codec2](https://github.com/drowe67/codec2): the voice of M17.
* **Mark Borgerding**, KISS FFT, used in Codec2.
* The author of [DSD](https://github.com/szechyjs/dsd): the AMBE interleave tables.
* **Texas Instruments**, DSPLIB and MATHLIB: FFT and sines for the encoder.
* The authors of [mbelib](https://github.com/szechyjs/mbelib) and [mbelib-neo](https://github.com/arancormonk/mbelib-neo): the decoder of
  OpenD74 and early versions; no longer included.

**References for checking** (not included)
* **G4KLX**, [MMDVMHost](https://github.com/g4klx/MMDVMHost), and the **M17 Project**, [libm17](https://github.com/M17-Project/libm17).
* JMBE and OP25's imbe_vocoder, for the IMBE tables.

**Lettering:** Fraunces, by The Fraunces Project Authors, and Archivo Narrow in the generated pictures, by The Archivo
Narrow Project Authors (both SIL Open Font License).

Somebody missing, or named wrongly? Please open an issue.

## Contributing

Issues and pull requests are welcome, especially:
- reports from other TH-D74 units (A and E) and from other hotspot setups. Say which version menu 991 shows. Please bring trouble with this
  fork here, not to 0xD74 or OpenD74;
- DSP performance work.

Keep test transmissions on parrots and echoes, and keep `make` producing images that have been tested on the air.

## Licence

Kenwouldn't is released under the **GNU General Public License v2.0 or later** (`LICENSE`). Included third-party code
keeps its own licence:

* xombe: MIT (`src/vocoder/xombe.LICENSE`), fetched by the build; `src/vocoder/xombe.diff` holds 0xD74's changes to it;
* the DSD AMBE interleave tables (`src/dmr_rx.c` and others): ISC (`src/COPYRIGHT.dsd`);
* `src/codec2/`: Codec2, LGPL-2.1 (`src/codec2/COPYING`, `README`);
* `src/vocoder/ti/`: parts of TI DSPLIB and MATHLIB, BSD-3-Clause (Texas Instruments, notices in the source files);
* `tools/thd74fw.py` and `tools/thd74flash.py`, and with them the installer: GPL-3.0 (`tools/COPYING.GPL3`; based on DD4CR's work; the flasher also follows swiftraccoon's
  `thd75-fw`, GPL-3.0).

Copyright (C) 2026 cspencer49519 and the contributors of OpenD74 (https://github.com/cspencer49519/OpenD74,
GPL-2.0-or-later), on which 0xD74 is based.<br>
Copyright (C) 2026 jcmerg and the contributors of 0xD74 (https://github.com/jcmerg/0xD74, GPL-2.0-or-later), on which
Kenwouldn't is based.

Changes in this fork: 2026, UnImAtrIXzEr0 and contributors, under the same licence; the [changelog](CHANGELOG.md) lists them.

The Kenwouldn't artwork (`src/arm/boot_logo.png`, `docs/logo.svg` and the editor's heading and icon) belongs to this fork. Its lettering is
set in Fraunces (SIL Open Font License).
