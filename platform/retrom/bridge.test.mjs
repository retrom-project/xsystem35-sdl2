import test from "node:test";
import assert from "node:assert/strict";
import {openAudio} from "./audio.mjs";
import {createSoundfontRequester} from "./bridge.mjs";

test("createSoundfontRequester deduplicates concurrent requests, retries after transient failure, and latches after install", async () => {
  let attempt = 0;
  let releaseSecond;
  const installed = [];
  const request = createSoundfontRequester({
    isStopped: () => false,
    loadSoundfont: () => {
      attempt += 1;
      if (attempt === 1) {
        return Promise.reject(new Error("transient network error"));
      }
      return new Promise((resolve) => {
        releaseSecond = () => resolve(new Uint8Array([0x52, 0x49, 0x46, 0x46]));
      });
    },
    installBytes: (bytes) => {
      installed.push(bytes);
      return true;
    },
  });

  // First call fails transiently; failure must clear the in-flight lock so a retry is allowed.
  request();
  await new Promise((resolve) => setTimeout(resolve, 10));
  assert.equal(attempt, 1);
  assert.equal(installed.length, 0);

  // Subsequent concurrent calls deduplicate while the retry is in flight.
  request();
  request();
  await new Promise((resolve) => setTimeout(resolve, 10));
  assert.equal(attempt, 2);

  releaseSecond();
  await new Promise((resolve) => setTimeout(resolve, 10));
  assert.equal(installed.length, 1);
  assert.deepEqual(installed[0], new Uint8Array([0x52, 0x49, 0x46, 0x46]));

  // Once installed, further calls are no-ops.
  request();
  await new Promise((resolve) => setTimeout(resolve, 10));
  assert.equal(attempt, 2);
});

test("openAudio pcm.start(0) plays loaded slot-0 buffer without clearing s.buffer first", async () => {
  const started = [];
  class FakeAudioContext {
    constructor() {
      this.state = "running";
      this.currentTime = 0;
      this.destination = {};
    }
    createGain() {
      return {gain: {value: 1, cancelScheduledValues() {}, setValueAtTime() {}, linearRampToValueAtTime() {}}, connect() {}, disconnect() {}};
    }
    createBufferSource() {
      const node = {
        buffer: null,
        loop: false,
        connect() {},
        disconnect() {},
        start(when, offset) { started.push({buffer: node.buffer, when, offset}); },
        stop() {},
      };
      return node;
    }
    async decodeAudioData() {
      return {duration: 0.25};
    }
    async resume() {}
    async suspend() {}
    async close() {}
  }
  const prev = globalThis.AudioContext;
  globalThis.AudioContext = FakeAudioContext;
  try {
    const audio = openAudio(null, null);
    const loaded = await audio.pcm.loadBytes(0, 1, 1, new Uint8Array([1, 2, 3, 4]), 1);
    assert.equal(loaded, true);
    const ok = audio.pcm.start(0, 1);
    assert.equal(ok, true);
    assert.equal(started.length, 1);
    assert.equal(started[0].buffer.duration, 0.25);
    assert.equal(audio.pcm.isPlaying(0), true);
    // Explicit stop(0) still clears slot-0 buffer afterward.
    audio.pcm.stop(0);
    assert.equal(audio.pcm.start(0, 1), false);
    await audio.close();
  } finally {
    globalThis.AudioContext = prev;
  }
});
