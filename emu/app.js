// made by tools/build.py: the emulator's parts (fm1.toml emu) and the app's own part of the page
import { compose } from "./parts/parts.js";
import * as reboot from "./parts/reboot.js";
import * as midi from "./parts/midi.js";
import * as own from "./app_own.js";
export const { attach, message } = compose({ reboot, midi }, own, { id: "flutter", name: "FLUTTER", backupExt: "bak" });
