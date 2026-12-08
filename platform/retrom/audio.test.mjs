import test from "node:test";
import assert from "node:assert/strict";
import {openAudio} from "./audio.mjs";

function makeMockAudioContext() {
  const createdSources = [];
  const createdGains = [];
  const ctx = {
    state: "suspended",
    currentTime: 0,
    destination: {kind: "dest"},
    async resume() {},
    async suspend() { this.state = "suspended"; },
    async close() { this.state = "closed"; },
    createGain() {
      const gainOps = [];
      const g = {
        gain: {
          value: 1,
          ops: gainOps,
          cancelScheduledValues(t) { gainOps.push(["cancel", t]); },
          setValueAtTime(v, t) { this.value = v; gainOps.push(["set", v, t]); },
          linearRampToValueAtTime(v, t) { gainOps.push(["ramp", v, t]); },
        },
        connect() {},
        disconnect() {},
      };
      createdGains.push(g);
      return g;
    },
    createBufferSource() {
      const src = {
        buffer: null,
        loop: false,
        onended: null,
        startedAt: null,
        stopped: false,
        connect() {},
        disconnect() {},
        start(when = 0, offset = 0, duration = undefined) {
          this.startedAt = {when, offset, duration};
        },
        stop() { this.stopped = true; },
      };
      createdSources.push(src);
      return src;
    },
    createChannelMerger() {
      return {connect() {}, disconnect() {}};
    },
    async decodeAudioData() {
      return {duration: 10.0};
    },
  };
  return {ctx, createdSources, createdGains};
}

test("PCM getPos returns >= 1 while playing (even when suspended) and pause/resume preserves offset", async () => {
  const {ctx, createdSources} = makeMockAudioContext();
  const prevAudioCtx = globalThis.AudioContext;
  globalThis.AudioContext = function MockAudioContext() { return ctx; };
  try {
    const audio = openAudio(null, null);
    const loaded = await audio.pcm.loadBytes(1, 1, 10, new Uint8Array([1, 2, 3, 4]), 1);
    assert.equal(loaded, true);

    // Suspended AudioContext: currentTime stays 0 right after start()
    assert.equal(audio.pcm.start(1, 1), true);
    assert.equal(audio.pcm.isPlaying(1), true);
    assert.equal(audio.pcm.getPos(1), 1);

    // Advance context.currentTime and pause
    ctx.currentTime = 2.5;
    assert.equal(audio.pcm.getPos(1), 2500);
    audio.pcm.pause(1);
    assert.equal(audio.pcm.isPlaying(1), false);
    assert.equal(audio.pcm.getPos(1), 0);

    // Resume must restart from saved offset ~2.5s
    ctx.currentTime = 5.0;
    audio.pcm.resume(1);
    assert.equal(audio.pcm.isPlaying(1), true);
    const resumedSrc = createdSources.at(-1);
    assert.equal(resumedSrc.startedAt.offset, 2.5);
    assert.equal(audio.pcm.getPos(1), 2500);

    await audio.close();
  } finally {
    globalThis.AudioContext = prevAudioCtx;
  }
});

test("cdPlayer fade completes on wall-clock time without deadlocking suspended AudioContext and resets gain on next track", async () => {
  const {ctx, createdGains} = makeMockAudioContext();
  const prevAudioCtx = globalThis.AudioContext;
  globalThis.AudioContext = function MockAudioContext() { return ctx; };
  try {
    const audio = openAudio(null, null);
    // masterGain is createdGains[0], cdGain is createdGains[1]
    const cdGain = createdGains[1];

    // Fade while stopped finishes immediately
    audio.cdPlayer.fade(200, 0, true);
    assert.equal(audio.cdPlayer.isFading(), false);

    // Start a track (context.currentTime remains frozen at 0)
    await audio.cdPlayer.playBytes(2, new Uint8Array([1, 2, 3, 4]), 1);
    assert.equal(audio.cdPlayer.getPosition() & 0xff, 2);

    // Fade to 0 with stop=true over 30ms while AudioContext is suspended
    audio.cdPlayer.fade(30, 0, true);
    assert.equal(audio.cdPlayer.isFading(), true);

    await new Promise(resolve => setTimeout(resolve, 60));
    assert.equal(audio.cdPlayer.isFading(), false);
    // Track should have been stopped and fade gain restored for future tracks
    assert.equal(audio.cdPlayer.getPosition(), 0);
    assert.equal(cdGain.gain.value, 1.0);

    // Play cached track 2 again -> starts at full gain 1.0
    assert.equal(audio.cdPlayer.playCached(2, 1), true);
    assert.equal(cdGain.gain.value, 1.0);

    // stopFade cancels active fade immediately
    audio.cdPlayer.fade(500, 0.2, true);
    assert.equal(audio.cdPlayer.isFading(), true);
    audio.cdPlayer.stopFade();
    assert.equal(audio.cdPlayer.isFading(), false);
    assert.equal(audio.cdPlayer.getPosition() & 0xff, 2);

    await audio.close();
  } finally {
    globalThis.AudioContext = prevAudioCtx;
  }
});
