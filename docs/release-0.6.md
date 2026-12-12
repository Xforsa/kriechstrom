# KRIECHSTROM 0.6

Eight live effects on the FX layer and SPINE, a chord progression the tracks follow.

## Added

- **Eight effects on the FX layer** (hold FX, G4 to G5), each at its own pace:
  - PRESS: the mix pumped on every quarter and driven
  - PISTON: the mix chopped, faster the longer it is held
  - BUILD: a high-pass rising over two bars, the full mix back the moment you let go
  - TUNNEL: the mix darkened and sent into the song's delay and reverb, its tail rings out
  - SHREDDER: the last beat's 1/16s repeated, cut up wilder over two bars (mono, from 61 BPM)
  - BLACKOUT: the power fails, the mix slows and darkens to a hum
  - SHORTWAVE: the mix in a narrow, drifting radio band
  - CORRODE: fewer samples and levels, crackle, worse the longer it is held
- **SPINE** (SCL > SPINE, SPINE 2): the key the tracks are in (AUTO, heard from the notes, or as set) and a
  progression of up to eight chords, one every 1, 2 or 4 bars. The tracks in FOLLOW (1 2 3 at first) play their
  notes moved to each chord's root, onto their scale when QNT is SEQ. Drum kits never follow. On SPINE's pages the
  keys play no notes and move the chords live. Nothing is written into the tracks. Saved with the project; a project
  from before loads with SPINE off.

## Changed

- The FX keys' default map: F3 repeat 1/8, G3 1/16, A3 reverse, B3 TAPE STOP, C4 FREEZE, D4 ECHO THROW, E4 ROLL,
  F4 GATE, G4 to G5 the eight new ones. Repeat 1/32, the filter sweeps, the octaves, FLANGER, PHASER and REV THROW
  are a PRESETS turn away on any key. A map set by hand stays as it is.

## Install

Back up first, then the [web installer](https://xforsa.github.io/kriechstrom/webapp/installer/) in Chrome or Edge,
or `python3 tools/fm1_install.py kriechstrom-0.6.fwsc`.

## Files

| File | What |
| --- | --- |
| `kriechstrom-0.6.fwsc` | the package: the app and the update loader |
| Source code (zip, tar.gz) | the complete source of this build (GPL-3.0): GitHub's archive of the tag |
| `SHA256SUMS` | checksums |

Built on [Felucca](https://github.com/hugelton/Felucca) by Leo Kuroshita, Hügelton Instruments, with parts of
[Glitchbox](https://github.com/erikdevos/glitchbox) by erikdevos. The screen reader's device side is Charles Vestal's
(fm1-base, MPL-2.0). GPL-3.0-only. Full history:
[CHANGELOG.md](https://github.com/Xforsa/kriechstrom/blob/main/CHANGELOG.md).
