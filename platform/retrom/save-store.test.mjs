import test from "node:test";
import assert from "node:assert/strict";
import {SaveStore, savePath} from "./save-store.mjs";

test("savePath validates and lowercases ASCII paths", () => {
  assert.equal(savePath("守神sa.ASD"), "守神sa.asd");
  assert.throws(() => savePath("../bad.asd"), /XSYSTEM35_SAVE_PATH_INVALID/);
  assert.throws(() => savePath("dir\\bad.asd"), /XSYSTEM35_SAVE_PATH_INVALID/);
});

test("SaveStore separates progress saves from msgskip and restores snapshots", () => {
  const store = new SaveStore("game-digest-1");
  assert.equal(store.status().progress, false);
  store.write("守神.msgskip", new Uint8Array(512).fill(1));
  assert.equal(store.status().progress, false);
  assert.throws(() => store.export(), /XSYSTEM35_NO_SAVE/);

  const payload = new Uint8Array(2048).fill(0x5a);
  store.write("守神sa.asd", payload);
  assert.equal(store.status().progress, true);
  assert.equal(store.status().changed, true);

  const exported = store.export();
  assert.equal(exported.snapshot.format, "xsystem35-save-files");
  assert.equal(exported.snapshot.files.length, 2);
  store.acknowledge(exported.revision);
  assert.equal(store.status().changed, false);

  const restored = new SaveStore("game-digest-1", exported.snapshot);
  assert.equal(restored.entries().length, 2);
  assert.deepEqual(
    restored.entries().find(e => e.path === "守神sa.asd")?.bytes,
    payload,
  );
});
