// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 flutter contributors
// The emulated USB stick's sectors (docs/DESIGN.md §8.3), in pieces of 64 KiB made as they are first written: a piece
// never written reads as zeros and takes no memory. The same class on both sides: the worklet's is the stick the
// firmware reads and writes, the page's its copy, which is kept in the browser. `changed` has the pieces written since
// it was last taken.

export const SECTOR = 512;
export const PIECE = 65536;
const PER = PIECE / SECTOR;

export class Disk {
  constructor(sectors) {
    this.sectors = sectors;
    this.pieces = new Map();              // its number -> Uint8Array(PIECE)
    this.changed = new Set();
  }

  /** lba's sectors into `to` (whole sectors): false if they are not all on the stick */
  read(lba, to) {
    if (lba + to.length / SECTOR > this.sectors) return false;
    for (let at = 0; at < to.length;) {
      const s = lba + at / SECTOR, off = (s % PER) * SECTOR, n = Math.min(PIECE - off, to.length - at);
      const p = this.pieces.get(Math.floor(s / PER));
      if (p) to.set(p.subarray(off, off + n), at);
      else to.fill(0, at, at + n);
      at += n;
    }
    return true;
  }

  /** `from` (whole sectors) onto the stick at lba */
  write(lba, from) {
    if (lba + from.length / SECTOR > this.sectors) return false;
    for (let at = 0; at < from.length;) {
      const s = lba + at / SECTOR, k = Math.floor(s / PER), off = (s % PER) * SECTOR;
      const n = Math.min(PIECE - off, from.length - at), part = from.subarray(at, at + n);
      let p = this.pieces.get(k);
      at += n;
      if (!p) {
        if (part.every((v) => v === 0)) continue;
        this.pieces.set(k, p = new Uint8Array(PIECE));
      }
      p.set(part, off);
      this.changed.add(k);
    }
    return true;
  }

  /** the pieces that are all zeros again, let go */
  tidy() {
    for (const k of this.changed) if (this.pieces.has(k) && this.pieces.get(k).every((v) => v === 0)) this.pieces.delete(k);
  }

  /** copies of pieces `which` (all, or a set of numbers): [[number, ArrayBuffer, or null: gone], ...] */
  copy(which = this.pieces.keys()) {
    return [...which].map((k) => [k, this.pieces.has(k) ? this.pieces.get(k).slice().buffer : null]);
  }

  /** what changed since the last take, copied */
  take() {
    const got = this.copy(this.changed);
    this.changed.clear();
    return got;
  }

  /** pieces as copy() gave them, put in (not counted as changed) */
  put(list) {
    for (const [k, buf] of list) {
      if (buf) this.pieces.set(k, new Uint8Array(buf));
      else this.pieces.delete(k);
    }
  }
}
