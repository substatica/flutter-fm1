// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 flutter contributors
// The emulated stick's files, as a computer sees them: stick.wasm (app/web/stick/stick_fs.c, the firmware's FatFs) over
// a Disk. No browser needed: the tests run it under node.

const WHY = { 1: "the stick could not be read", 4: "it isn't there", 5: "it isn't there", 6: "its name can't be used on a stick",
              7: "the stick is full, or the folder isn't empty", 8: "there is one of that name", 13: "the stick has no file system" };
const enc = new TextEncoder(), dec = new TextDecoder();

export class Volume {
  /** wasm: stick.wasm's bytes; disk: the Disk it is on */
  static async open(wasm, disk) {
    const v = new Volume();
    v.disk = disk;
    const env = {
      disk_move: (lba, at, n, write) => {
        const b = new Uint8Array(v.ex.memory.buffer, at, n * 512);
        return (write ? v.disk.write(lba >>> 0, b) : v.disk.read(lba >>> 0, b)) ? 0 : 1;
      },
    };
    const none = new Proxy({}, { get: () => () => 0 });
    const { instance } = await WebAssembly.instantiate(wasm, { env: new Proxy(env, { get: (t, k) => t[k] || (() => 0) }), wasi_snapshot_preview1: none });
    v.ex = instance.exports;
    if (v.ex._initialize) v.ex._initialize();
    return v;
  }
  ok(r, what) {
    if (r < 0) throw new Error(`${what}: ${WHY[-r] || `FatFs error ${-r}`}`);
    return r;
  }
  path(p) {
    const b = enc.encode(p), size = this.ex.fs_text_size();
    if (b.length >= size) throw new Error(`${p}: its name is too long`);
    const t = new Uint8Array(this.ex.memory.buffer, this.ex.fs_text(), size);
    t.set(b);
    t[b.length] = 0;
  }
  name() {
    const t = new Uint8Array(this.ex.memory.buffer, this.ex.fs_text(), this.ex.fs_text_size());
    return dec.decode(t.slice(0, t.indexOf(0)));
  }
  bytes(n) { return new Uint8Array(this.ex.memory.buffer, this.ex.fs_data(), n); }

  format() { this.ok(this.ex.fs_format(this.disk.sectors), "Formatting the stick"); this.mount(); }
  mount() { this.ok(this.ex.fs_mount(this.disk.sectors), "The stick"); }
  demo() { this.ok(this.ex.fs_demo(), "The demo loops"); }
  /** bytes free */
  free() { return (this.ex.fs_free() >>> 0) * 512; }
  /** 0 not there, 1 a file, 2 a folder */
  has(path) { this.path(path); return this.ok(this.ex.fs_stat(), path); }

  /** every file and folder: [{ path, dir, size }], a folder before what is in it, each folder's by name */
  list(top = "/", deep = 8) {
    const here = [], out = [];
    this.path(top);
    this.ok(this.ex.fs_dir(), top);
    for (let r; (r = this.ok(this.ex.fs_next(), top)) !== 0;)
      here.push({ path: (top === "/" ? "/" : top + "/") + this.name(), dir: r === 2, size: r === 2 ? 0 : this.ex.fs_size() >>> 0 });
    here.sort((a, b) => (b.dir - a.dir) || a.path.localeCompare(b.path, undefined, { numeric: true }));
    for (const f of here) {
      out.push(f);
      if (f.dir && deep > 1) out.push(...this.list(f.path, deep - 1));
    }
    return out;
  }
  read(path) {
    const parts = [];
    this.path(path);
    this.ok(this.ex.fs_open(), path);
    for (let n; (n = this.ok(this.ex.fs_read(), path)) > 0;) parts.push(this.bytes(n).slice());
    this.ex.fs_close();
    return parts;
  }
  folder(path) {                          // and the folders it is in
    let at = "";
    for (const d of path.split("/").filter(Boolean)) {
      at += "/" + d;
      this.path(at);
      this.ok(this.ex.fs_mkdir(), at);
    }
  }
  /** a new file, u8 its bytes, its folder made if need be; another name ("Loop 2.wav") if that one is taken: the path */
  add(path, u8) {
    const cut = path.lastIndexOf("/"), dot = path.lastIndexOf(".") > cut ? path.lastIndexOf(".") : path.length;
    let to = path;
    if (cut > 0) this.folder(path.slice(0, cut));
    for (let k = 2; this.has(to); k++) to = `${path.slice(0, dot)} ${k}${path.slice(dot)}`;
    if (this.free() < u8.length + 65536) throw new Error(`${path}: there isn't room for it on the stick`);
    this.path(to);
    this.ok(this.ex.fs_create(u8.length), to);
    try {
      const max = this.ex.fs_data_size();
      for (let at = 0; at < u8.length; at += max) {
        const part = u8.subarray(at, at + max);
        this.bytes(part.length).set(part);
        this.ok(this.ex.fs_write(part.length), to);
      }
    } finally {
      this.ex.fs_close();
    }
    return to;
  }
  remove(path) {
    this.path(path);
    this.ok(this.ex.fs_remove(), path);
    this.disk.tidy();
  }
}

/** a file's or a folder's name as FAT takes it */
export function fatName(s) {
  return s.normalize("NFC").replace(/[\u0000-\u001f"*/:<>?\\|]/g, "_").replace(/[. ]+$/, "").slice(0, 120) || "Untitled";
}

/** one or two channels of samples (Float32Array) as a 16-bit WAV's bytes */
export function wav16(channels, rate) {
  const ch = Math.min(2, channels.length), n = channels[0].length, out = new Uint8Array(44 + n * ch * 2), v = new DataView(out.buffer);
  const id = (at, s) => { for (let i = 0; i < 4; i++) out[at + i] = s.charCodeAt(i); };
  id(0, "RIFF"); v.setUint32(4, out.length - 8, true); id(8, "WAVE");
  id(12, "fmt "); v.setUint32(16, 16, true); v.setUint16(20, 1, true); v.setUint16(22, ch, true);
  v.setUint32(24, rate, true); v.setUint32(28, rate * ch * 2, true); v.setUint16(32, ch * 2, true); v.setUint16(34, 16, true);
  id(36, "data"); v.setUint32(40, n * ch * 2, true);
  for (let i = 0, at = 44; i < n; i++)
    for (let c = 0; c < ch; c++, at += 2) v.setInt16(at, Math.max(-32768, Math.min(32767, Math.round(channels[c][i] * 32767))), true);
  return out;
}
