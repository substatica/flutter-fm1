// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 flutter contributors
// The emulated stick kept in this browser (IndexedDB), a record for each of its 64 KiB pieces, so that what the
// firmware writes is a small write here. Each save is one transaction: a page closed in the middle leaves the stick as
// it was at the save before. One page at a time has it (a Web Lock): in a second, the stick is a copy and is not kept.

const DB = "flutter-emu-stick";
let held = true;                          // this page's to write

function db() {
  return new Promise((res, rej) => {
    const r = indexedDB.open(DB, 1);
    r.onupgradeneeded = () => { r.result.createObjectStore("pieces"); r.result.createObjectStore("about"); };
    r.onsuccess = () => res(r.result);
    r.onerror = () => rej(r.error);
  });
}
async function go(mode, fn) {
  const d = await db();
  return new Promise((res, rej) => {
    const t = d.transaction(["pieces", "about"], mode), out = fn(t.objectStore("pieces"), t.objectStore("about"));
    t.oncomplete = () => { d.close(); res(out); };
    t.onerror = t.onabort = () => { d.close(); rej(t.error); };
  });
}

/** this page's stick, if no other page has it: false, another has */
export function claim() {
  if (!navigator.locks) return Promise.resolve(true);
  return new Promise((res) => {
    navigator.locks.request(DB, { ifAvailable: true }, (lock) => {
      held = !!lock;
      res(held);
      return lock ? new Promise(() => {}) : undefined;       // (kept until the page goes)
    }).catch(() => res(true));
  });
}
/** { sectors, pieces } as it was kept, or null */
export async function load() {
  const r = await go("readonly", (p, a) => ({ about: a.get("stick"), keys: p.getAllKeys(), bufs: p.getAll() }));
  if (!r.about.result) return null;
  return { sectors: r.about.result.sectors, pieces: r.keys.result.map((k, i) => [k, r.bufs.result[i]]) };
}
let last = Promise.resolve();             // the saves, one after another
/** pieces (Disk.copy's) put by; fresh: the stick is a new one, the old one's pieces gone */
export function save(sectors, pieces, fresh = false) {
  if (!held) return Promise.resolve();
  return last = last.catch(() => {}).then(() => go("readwrite", (p, a) => {
    if (fresh) p.clear();
    a.put({ sectors }, "stick");
    for (const [k, buf] of pieces) if (buf) p.put(buf, k); else p.delete(k);
  }));
}
