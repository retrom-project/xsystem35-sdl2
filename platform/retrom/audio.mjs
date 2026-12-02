// Retrom additions: GPL-2.0-or-later.
// WebAudio engine for xsystem35: masterGain (host volume + pause/resume), PCM slots, and BGM/CDDA player.

export function openAudio(doc, canvas) {
  const AudioCtx = globalThis.AudioContext || globalThis.webkitAudioContext;
  const noopPcm = {
    reset: () => {},
    loadCached: () => false,
    loadBytes: async () => false,
    loadMixLR: async () => false,
    unload: () => {},
    start: () => false,
    stop: () => {},
    fadeout: () => {},
    pause: () => {},
    resume: () => {},
    getPos: () => 0,
    setVol: () => {},
    getWaveLen: () => 0,
    isPlaying: () => false,
    setValance: () => {},
  };
  const noopCd = {
    playCached: () => false,
    playBytes: async () => {},
    stop: () => {},
    fade: () => {},
    getPosition: () => 0,
    setValance: () => {},
  };
  if (!AudioCtx) {
    return {
      getDestNode: () => null,
      pcm: noopPcm,
      cdPlayer: noopCd,
      setVolume: () => {},
      pause: async () => {},
      resume: async () => {},
      close: async () => {},
    };
  }

  const context = new AudioCtx({latencyHint: "balanced"});
  const masterGain = context.createGain();
  masterGain.gain.value = 1;
  masterGain.connect(context.destination);

  let paused = false;
  let closed = false;

  const tryResume = () => {
    if (!paused && !closed && context.state === "suspended") {
      void context.resume().catch(() => {});
    }
  };

  const gestureEvents = ["keydown", "pointerdown", "mousedown", "touchstart"];
  const gestureTargets = [doc, canvas].filter(Boolean);
  for (const el of gestureTargets) {
    for (const type of gestureEvents) {
      el.addEventListener(type, tryResume, {passive: true, capture: true});
    }
  }

  const onVisibility = () => {
    if (doc && doc.visibilityState === "visible") {
      tryResume();
    }
  };
  doc?.addEventListener("visibilitychange", onVisibility);

  // --- PCM slots (1 + 128) ---
  const PCM_SLOTS = 129;
  const MAX_VALANCE = 16;
  const valance = new Array(MAX_VALANCE).fill(1.0);
  const wavCache = new Map();
  const bgmCache = new Map();
  const slots = Array.from({length: PCM_SLOTS}, () => ({
    buffer: null,
    rightBuffer: null,
    node: null,
    rightNode: null,
    gainNode: null,
    gain: 1.0,
    channel: 1,
    startTime: null,
    playing: false,
  }));

  const effectiveGain = (slot) => {
    const s = slots[slot];
    return Math.max(0, Math.min(2, s.gain * (valance[s.channel] ?? 1.0)));
  };

  const stopSlot = (slot, clearBuffer = false) => {
    const s = slots[slot];
    if (!s) return;
    s.playing = false;
    s.startTime = null;
    for (const key of ["node", "rightNode"]) {
      if (s[key]) {
        try {
          s[key].onended = null;
          s[key].stop();
          s[key].disconnect();
        } catch {}
        s[key] = null;
      }
    }
    if (s.gainNode) {
      try { s.gainNode.disconnect(); } catch {}
      s.gainNode = null;
    }
    if (clearBuffer || slot === 0) {
      s.buffer = null;
      s.rightBuffer = null;
    }
  };

  const pcm = {
    reset() {
      for (let i = 0; i < PCM_SLOTS; i++) stopSlot(i, true);
    },
    loadCached(slot, cacheKind, cacheNo, ch) {
      if (slot < 0 || slot >= PCM_SLOTS) return false;
      const map = cacheKind === 1 ? wavCache : cacheKind === 2 ? bgmCache : null;
      const buf = map?.get(cacheNo);
      if (!buf) return false;
      stopSlot(slot, true);
      slots[slot].channel = ch >= 0 && ch < MAX_VALANCE ? ch : 1;
      slots[slot].buffer = buf;
      return true;
    },
    async loadBytes(slot, cacheKind, cacheNo, bytes, ch) {
      if (closed || slot < 0 || slot >= PCM_SLOTS) return false;
      stopSlot(slot, true);
      slots[slot].channel = ch >= 0 && ch < MAX_VALANCE ? ch : 1;
      try {
        tryResume();
        const copy = bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength);
        const decoded = await context.decodeAudioData(copy);
        if (closed) return false;
        if (cacheKind === 1) {
          if (wavCache.size > 64) wavCache.clear();
          wavCache.set(cacheNo, decoded);
        } else if (cacheKind === 2) {
          if (bgmCache.size > 16) bgmCache.clear();
          bgmCache.set(cacheNo, decoded);
        }
        slots[slot].buffer = decoded;
        return true;
      } catch {
        return false;
      }
    },
    async loadMixLR(slot, bytesL, bytesR, ch) {
      if (closed || slot < 0 || slot >= PCM_SLOTS) return false;
      stopSlot(slot, true);
      slots[slot].channel = ch >= 0 && ch < MAX_VALANCE ? ch : 1;
      try {
        tryResume();
        const [bufL, bufR] = await Promise.all([
          context.decodeAudioData(bytesL.buffer.slice(bytesL.byteOffset, bytesL.byteOffset + bytesL.byteLength)),
          context.decodeAudioData(bytesR.buffer.slice(bytesR.byteOffset, bytesR.byteOffset + bytesR.byteLength)),
        ]);
        if (closed) return false;
        slots[slot].buffer = bufL;
        slots[slot].rightBuffer = bufR;
        return true;
      } catch {
        return false;
      }
    },
    unload(slot) {
      stopSlot(slot, true);
    },
    start(slot, loop) {
      const s = slots[slot];
      if (closed || !s || !s.buffer) return false;
      stopSlot(slot, false);
      tryResume();
      const gainNode = context.createGain();
      gainNode.gain.value = effectiveGain(slot);
      gainNode.connect(masterGain);
      s.gainNode = gainNode;

      if (s.rightBuffer) {
        const lsrc = context.createBufferSource();
        const rsrc = context.createBufferSource();
        lsrc.buffer = s.buffer;
        rsrc.buffer = s.rightBuffer;
        const merger = context.createChannelMerger(2);
        merger.connect(gainNode);
        lsrc.connect(merger, 0, 0);
        rsrc.connect(merger, 0, 1);
        let ended = 0;
        const onEnd = () => {
          ended += 1;
          if (ended >= 2 && s.node === lsrc) {
            s.playing = false;
            s.startTime = null;
          }
        };
        lsrc.onended = onEnd;
        rsrc.onended = onEnd;
        s.node = lsrc;
        s.rightNode = rsrc;
        s.playing = true;
        s.startTime = context.currentTime;
        lsrc.start();
        rsrc.start();
        return true;
      }

      const src = context.createBufferSource();
      src.buffer = s.buffer;
      src.connect(gainNode);
      src.onended = () => {
        if (s.node === src) {
          s.playing = false;
          s.startTime = null;
        }
      };
      if (loop !== 1) src.loop = true;
      s.node = src;
      s.playing = true;
      s.startTime = context.currentTime;
      if (loop <= 1) {
        src.start();
      } else {
        src.start(0, 0, s.buffer.duration * loop);
      }
      return true;
    },
    stop(slot) {
      stopSlot(slot, false);
    },
    fadeout(slot, msec) {
      const s = slots[slot];
      if (!s || !s.playing || !s.gainNode) return;
      if (msec <= 0) {
        stopSlot(slot, false);
        return;
      }
      const endAt = context.currentTime + msec / 1000;
      s.gainNode.gain.linearRampToValueAtTime(0, endAt);
      try {
        s.node?.stop(endAt);
        s.rightNode?.stop(endAt);
      } catch {}
    },
    pause() {},
    resume() {},
    getPos(slot) {
      const s = slots[slot];
      if (!s || !s.playing || s.startTime === null) return 0;
      return Math.max(0, Math.round((context.currentTime - s.startTime) * 1000));
    },
    setVol(slot, vol) {
      const s = slots[slot];
      if (!s) return;
      s.gain = Math.max(0, Math.min(1, vol / 100));
      if (s.gainNode) s.gainNode.gain.value = effectiveGain(slot);
    },
    getWaveLen(slot) {
      const s = slots[slot];
      if (!s || !s.buffer) return 0;
      const d = s.rightBuffer ? Math.max(s.buffer.duration, s.rightBuffer.duration) : s.buffer.duration;
      return Math.round(d * 1000);
    },
    isPlaying(slot) {
      return Boolean(slots[slot]?.playing);
    },
    setValance(vols) {
      for (let i = 0; i < MAX_VALANCE; i++) {
        valance[i] = (i < vols.length ? vols[i] : 100) / 100;
      }
      for (let i = 0; i < PCM_SLOTS; i++) {
        if (slots[i].gainNode) slots[i].gainNode.gain.value = effectiveGain(i);
      }
    },
  };

  // --- BGM / CDDA player (WebAudio BufferSource -> masterGain) ---
  let cdTrack = 0;
  let cdNode = null;
  let cdStartTime = 0;
  let cdGeneration = 0;
  let cdValance = 1.0;
  let cdFadeGain = 1.0;
  const cdCache = new Map();
  const MAX_CD_CACHE = 4;
  const cdGain = context.createGain();
  cdGain.gain.value = 1.0;
  cdGain.connect(masterGain);

  const stopCdNow = () => {
    cdGeneration += 1;
    cdTrack = 0;
    if (cdNode) {
      try {
        cdNode.onended = null;
        cdNode.stop();
        cdNode.disconnect();
      } catch {}
      cdNode = null;
    }
  };

  const startDecodedCd = (track, decoded, loop) => {
    const src = context.createBufferSource();
    src.buffer = decoded;
    src.loop = Boolean(loop);
    src.connect(cdGain);
    src.onended = () => {
      if (cdNode === src) {
        cdNode = null;
        cdTrack = 0;
      }
    };
    cdNode = src;
    cdStartTime = context.currentTime;
    src.start();
  };

  const cdPlayer = {
    playCached(track, loop) {
      const key = track & 0xff;
      const decoded = cdCache.get(key);
      if (closed || !decoded) return false;
      cdCache.delete(key);
      cdCache.set(key, decoded);
      stopCdNow();
      cdTrack = key;
      tryResume();
      startDecodedCd(key, decoded, loop);
      return true;
    },
    async playBytes(track, bytes, loop) {
      stopCdNow();
      if (closed || !bytes || bytes.byteLength === 0) return;
      const gen = ++cdGeneration;
      const key = track & 0xff;
      cdTrack = key;
      try {
        tryResume();
        const copy = bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength);
        const decoded = await context.decodeAudioData(copy);
        if (closed || gen !== cdGeneration) return;
        cdCache.delete(key);
        if (cdCache.size >= MAX_CD_CACHE) {
          const oldest = cdCache.keys().next().value;
          cdCache.delete(oldest);
        }
        cdCache.set(key, decoded);
        startDecodedCd(key, decoded, loop);
      } catch {
        if (gen === cdGeneration) cdTrack = 0;
      }
    },
    stop(fadeMs = 0) {
      if (fadeMs > 0 && cdNode) {
        const gen = cdGeneration;
        const endAt = context.currentTime + fadeMs / 1000;
        cdGain.gain.cancelScheduledValues(context.currentTime);
        cdGain.gain.setValueAtTime(cdGain.gain.value, context.currentTime);
        cdGain.gain.linearRampToValueAtTime(0, endAt);
        setTimeout(() => {
          if (gen === cdGeneration) stopCdNow();
        }, fadeMs + 20);
        return;
      }
      stopCdNow();
    },
    fade(durationMs, target) {
      cdFadeGain = Math.max(0, Math.min(1, target));
      const desired = cdFadeGain * cdValance;
      cdGain.gain.cancelScheduledValues(context.currentTime);
      if (durationMs <= 0) {
        cdGain.gain.setValueAtTime(desired, context.currentTime);
      } else {
        cdGain.gain.setValueAtTime(cdGain.gain.value, context.currentTime);
        cdGain.gain.linearRampToValueAtTime(desired, context.currentTime + durationMs / 1000);
      }
    },
    getPosition() {
      if (!cdTrack || !cdNode) return 0;
      const frames = Math.max(0, Math.round((context.currentTime - cdStartTime) * 75));
      return (cdTrack & 0xff) | (frames << 8);
    },
    setValance(vol) {
      cdValance = Math.max(0, Math.min(1, vol / 100));
      cdGain.gain.setValueAtTime(cdFadeGain * cdValance, context.currentTime);
    },
  };

  return {
    getDestNode() {
      tryResume();
      return masterGain;
    },
    pcm,
    cdPlayer,
    setVolume(value) {
      const clamped = Math.max(0, Math.min(1, Number.isFinite(value) ? value : 1));
      masterGain.gain.value = clamped;
    },
    async pause() {
      paused = true;
      if (!closed && context.state === "running") {
        await context.suspend().catch(() => {});
      }
    },
    async resume() {
      paused = false;
      if (!closed && context.state === "suspended") {
        await context.resume().catch(() => {});
      }
    },
    async close() {
      closed = true;
      pcm.reset();
      stopCdNow();
      wavCache.clear();
      bgmCache.clear();
      cdCache.clear();
      doc?.removeEventListener("visibilitychange", onVisibility);
      for (const el of gestureTargets) {
        for (const type of gestureEvents) {
          el.removeEventListener(type, tryResume, {capture: true});
        }
      }
      if (context.state !== "closed") {
        await context.close().catch(() => {});
      }
    },
  };
}
