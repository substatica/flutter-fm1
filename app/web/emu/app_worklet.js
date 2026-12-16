// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 flutter contributors
// flutter's part of the browser emulator's worklet (docs/DESIGN.md §8.3; fm1-base's web/emu/worklet.js loads it): the
// USB stick in the emulated FM-1's port. The firmware's sector reads and writes (app/web.c, stick_move) are copies
// to and from a Disk here, never a wait. What it wrote goes to the page every half second, which keeps it.
// From the page: { cmd: "plug", sectors, pieces } | "unplug" | "flush" | "port" (the USB PORT row to STICK)
//   | { cmd: "value", name } | "log".
// To the page: { cmd: "hello" } (a start: the page plugs its stick in), "wrote" (pieces), "out" (the stick pulled out,
//   all it wrote sent before), "state" (port, up: the row, the library on the rack), "value", "log".
import { Disk } from "./stick/disk.js";

const EVERY_S = 0.5;
let mem = null, disk = null, lastLook = 0, state = "";
const text = (fm1, at, n) => { let s = ""; for (const c of new Uint8Array(fm1.mem.buffer, at, n)) s += String.fromCharCode(c); return s; };
const say = (fm1, m, transfer = []) => fm1.port.postMessage({ ...m, type: "app" }, transfer);

function wrote(fm1) {
  if (!disk || !disk.changed.size) return;
  const pieces = disk.take();
  say(fm1, { cmd: "wrote", pieces }, pieces.map((p) => p[1]).filter(Boolean));
}
function look(fm1) {
  const s = { port: fm1.ex.web_port(), up: fm1.ex.web_stick_up(), in: disk ? 1 : 0 };
  if (JSON.stringify(s) === state) return;
  state = JSON.stringify(s);
  say(fm1, { cmd: "state", ...s });
}

globalThis.fm1App = {
  env: {
    stick_move(lba, at, n, write) {
      if (!disk) return 1;
      const b = new Uint8Array(mem.buffer, at, n * 512);
      return (write ? disk.write(lba >>> 0, b) : disk.read(lba >>> 0, b)) ? 0 : 1;
    },
  },
  load(fm1) {                               // (a restart too: the stick stays in, as in an FM-1 switched off and on)
    mem = fm1.mem;
    state = "";
    if (disk) fm1.ex.web_stick(disk.sectors);
    else say(fm1, { cmd: "hello" });
  },
  message(fm1, m) {
    if (m.cmd === "plug") {
      wrote(fm1);
      disk = new Disk(m.sectors);
      disk.put(m.pieces);
      fm1.ex.web_stick(m.sectors);
      state = "";                           // (said again, though it may be as it was by the next look)
    } else if (m.cmd === "unplug") {
      fm1.ex.web_stick(0);
      wrote(fm1);
      disk = null;
      state = "";
      say(fm1, { cmd: "out" });
    } else if (m.cmd === "flush") {
      wrote(fm1);
    } else if (m.cmd === "port") {
      fm1.ex.web_port_stick();
    } else if (m.cmd === "value") {
      const at = fm1.ex.web_name_buf(), b = new Uint8Array(fm1.mem.buffer, at, 64).fill(0);
      for (let i = 0; i < m.name.length && i < 63; i++) b[i] = m.name.charCodeAt(i);
      say(fm1, { cmd: "value", name: m.name, value: fm1.ex.web_value() });
    } else if (m.cmd === "log") {
      const at = fm1.ex.web_log(), w = fm1.ex.web_log_w() >>> 0, size = fm1.ex.web_log_size(), k = w % size;
      say(fm1, { cmd: "log", log: w < size ? text(fm1, at, w) : text(fm1, at + k, size - k) + text(fm1, at, k) });
    }
  },
  process(fm1) {
    if (currentTime - lastLook < EVERY_S) return;
    lastLook = currentTime;
    wrote(fm1);
    look(fm1);
  },
};
