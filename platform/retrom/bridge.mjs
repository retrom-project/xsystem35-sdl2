// Retrom additions: GPL-2.0-or-later.
// xsystem35-host-v1 bridge connecting Retrom mountFileSaveCore to the Emscripten pthread WASM core.

import {openAudio} from "./audio.mjs";
import {createDialogController} from "./dialogs.mjs";
import {createPthreadIoInputGuard} from "./io-guard.mjs";
import {SaveStore} from "./save-store.mjs";
import {normalizeTextHook} from "./text-hook.mjs";

export const abi = "xsystem35-host-v1";

/** Deduplicates in-flight lazy soundfont fetches while allowing retry after transient failures. */
export function createSoundfontRequester({loadSoundfont, installBytes, isStopped, initialLoaded = false}) {
  let loading = false;
  let loaded = Boolean(initialLoaded);
  return () => {
    if (isStopped() || loaded || loading || typeof loadSoundfont !== "function") return;
    loading = true;
    Promise.resolve()
      .then(() => loadSoundfont())
      .then((result) => {
        loading = false;
        if (isStopped() || !result) return;
        const bytes = result instanceof Uint8Array
          ? result
          : ArrayBuffer.isView(result)
            ? new Uint8Array(result.buffer, result.byteOffset, result.byteLength)
            : result instanceof ArrayBuffer
              ? new Uint8Array(result)
              : null;
        if (!bytes || bytes.byteLength === 0) return;
        if (installBytes(bytes)) {
          loaded = true;
        }
      })
      .catch(() => {
        loading = false;
        // Optional MIDI soundfont download failure must not terminate the game;
        // a subsequent midi_start can retry once the network recovers.
      });
  };
}

function rgbaToPngBlob(doc, rgba, width, height) {
  const off = doc.createElement("canvas");
  off.width = width;
  off.height = height;
  const ctx = off.getContext("2d");
  if (!ctx) return Promise.reject(new Error("PLAYER_SCREENSHOT_UNAVAILABLE"));
  const imageData = new ImageData(new Uint8ClampedArray(rgba), width, height);
  ctx.putImageData(imageData, 0, 0);
  return new Promise((resolve, reject) => {
    off.toBlob(
      blob => (blob && blob.size > 0 ? resolve(blob) : reject(new Error("PLAYER_SCREENSHOT_UNAVAILABLE"))),
      "image/png",
    );
  });
}

export async function create(options) {
  const {
    canvas,
    files,
    readFile,
    identity,
    restore = null,
    wasmURL,
    emscriptenJsURL,
    fontURL,
    soundfontURL,
    loadSoundfont,
    textEncoding = "auto",
    textHook = null,
    onExit,
    onFailure,
  } = options;

  if (!globalThis.crossOriginIsolated || typeof SharedArrayBuffer !== "function") {
    throw new Error("XSYSTEM35_ISOLATION_REQUIRED");
  }
  if (!wasmURL || !emscriptenJsURL || !fontURL) {
    throw new Error("XSYSTEM35_CORE_ASSETS_MISSING");
  }
  const textHookBytes = normalizeTextHook(textHook);

  const doc = canvas.ownerDocument || document;
  canvas.id = "canvas";
  canvas.tabIndex = 0;
  canvas.style.outline = "none";
  const focusCanvas = () => {
    try { canvas.focus({preventScroll: true}); } catch {}
  };
  const suppressContextMenu = (e) => e.preventDefault();
  canvas.addEventListener("mousedown", focusCanvas, {capture: true, passive: true});
  canvas.addEventListener("contextmenu", suppressContextMenu);

  const store = new SaveStore(identity, restore);
  const audio = openAudio(doc, canvas);

  const [fontResp, sfResp] = await Promise.all([
    fetch(fontURL),
    !loadSoundfont && soundfontURL ? fetch(soundfontURL) : Promise.resolve(null),
  ]);
  if (!fontResp.ok) {
    await audio.close();
    throw new Error("XSYSTEM35_FONT_LOAD_FAILED");
  }
  const fontBytes = new Uint8Array(await fontResp.arrayBuffer());
  const soundfontBytes = sfResp && sfResp.ok ? new Uint8Array(await sfResp.arrayBuffer()) : null;

  let mod = null;
  let ipcPtr = 0;
  let dataPtr = 0;
  let stopped = false;
  let exitReported = false;
  let closing = null;
  let readyResolve = null;
  let readyReject = null;
  const readyPromise = new Promise((resolve, reject) => {
    readyResolve = resolve;
    readyReject = reject;
  });

  const ioGuard = createPthreadIoInputGuard({
    canvas,
    doc,
    isIpcBusy: () => Boolean(!stopped && mod && ipcPtr && Atomics.load(mod.HEAP32, ipcPtr >> 2) === 1),
  });

  const dialogs = createDialogController(doc, (value) => {
    if (mod && typeof mod._retrom_dialog_resolve === "function") {
      mod._retrom_dialog_resolve(value | 0);
    }
  });

  const reportFailure = (error) => {
    const err = error instanceof Error ? error : new Error(String(error));
    if (readyReject) {
      const reject = readyReject;
      readyResolve = null;
      readyReject = null;
      reject(err);
    } else if (!stopped) {
      onFailure?.(err);
      void close().catch(() => {});
    }
  };

  const finishContentRead = (stateVal, bytesRead) => {
    if (!mod || !ipcPtr) return;
    const base = ipcPtr >> 2;
    mod.HEAP32[base + 5] = bytesRead | 0;
    Atomics.store(mod.HEAP32, base, stateVal | 0);
    Atomics.notify(mod.HEAP32, base);
  };

  const handleContentRead = () => {
    if (stopped || !mod || !ipcPtr || !dataPtr) {
      finishContentRead(-2, 0);
      return;
    }
    const base = ipcPtr >> 2;
    const fileId = mod.HEAP32[base + 1];
    const offsetLo = mod.HEAP32[base + 2] >>> 0;
    const offsetHi = mod.HEAP32[base + 3] >>> 0;
    const length = mod.HEAP32[base + 4] >>> 0;
    const offset = offsetHi * 4294967296 + offsetLo;
    const entry = files[fileId];
    if (!entry || length === 0 || offset + length > entry.sizeBytes) {
      finishContentRead(-1, 0);
      return;
    }
    try {
      const result = readFile(entry.path, offset, length);
      if (result instanceof Uint8Array) {
        mod.HEAPU8.set(result, dataPtr);
        finishContentRead(2, result.byteLength);
        return;
      }
      const endRead = ioGuard.beginRead();
      Promise.resolve(result).then(
        (bytes) => {
          if (stopped || !mod) {
            finishContentRead(-2, 0);
            endRead();
            return;
          }
          mod.HEAPU8.set(bytes, dataPtr);
          finishContentRead(2, bytes.byteLength);
          endRead();
        },
        () => {
          finishContentRead(-1, 0);
          endRead();
        },
      );
    } catch {
      finishContentRead(-1, 0);
    }
  };

  const close = () => (closing ??= (async () => {
    stopped = true;
    ioGuard.dispose();
    canvas.removeEventListener("mousedown", focusCanvas, {capture: true});
    canvas.removeEventListener("contextmenu", suppressContextMenu);
    dialogs.dispose();
    if (mod) {
      try {
        if (typeof mod._retrom_remove_event_listeners === "function") {
          mod._retrom_remove_event_listeners();
        }
      } catch {}
      try {
        if (typeof mod._retrom_request_shutdown === "function") {
          mod._retrom_request_shutdown();
        }
      } catch {}
      if (ipcPtr) {
        try { finishContentRead(-2, 0); } catch {}
      }
      await new Promise(r => setTimeout(r, 80));
      try {
        mod.PThread?.terminateAllThreads?.();
      } catch {}
    }
    await audio.close();
  })());

  const requestSoundfont = createSoundfontRequester({
    loadSoundfont,
    isStopped: () => stopped,
    initialLoaded: Boolean(soundfontBytes),
    installBytes: (bytes) => {
      if (!mod) return false;
      const sfPtr = mod._malloc(bytes.byteLength);
      if (!sfPtr) return false;
      try {
        mod.HEAPU8.set(bytes, sfPtr);
        mod._retrom_set_soundfont_bytes(sfPtr, bytes.byteLength);
        return true;
      } finally {
        mod._free(sfPtr);
      }
    },
  });

  const shell = {
    get_audio_dest_node: () => audio.getDestNode(),
    pcm: audio.pcm,
    cdPlayer: audio.cdPlayer,
    request_soundfont: requestSoundfont,
    on_content_read: handleContentRead,
    on_save_write: (path, bytes) => {
      if (stopped) return;
      try {
        store.write(path, bytes);
      } catch (error) {
        reportFailure(error);
      }
    },
    on_save_remove: (path) => {
      if (stopped) return;
      try {
        store.remove(path);
      } catch (error) {
        reportFailure(error);
      }
    },
    show_dialog: (kind, title, message) => {
      if (stopped) {
        mod?._retrom_dialog_resolve?.(0);
        return;
      }
      dialogs.show(kind, title, message);
    },
    set_title: () => {},
    on_size: (width, height) => {
      if (width > 0 && height > 0) {
        canvas.style.aspectRatio = `${width} / ${height}`;
      }
    },
    on_ready: () => {
      if (readyResolve) {
        const resolve = readyResolve;
        readyResolve = null;
        readyReject = null;
        resolve();
      }
    },
    on_exit: () => {
      if (stopped || exitReported) return;
      exitReported = true;
      onExit?.();
    },
    on_error: (msg) => {
      const cleaned = String(msg || "xsystem35 error").trim();
      reportFailure(new Error(cleaned || "XSYSTEM35_RUNTIME_ERROR"));
    },
  };

  try {
    const factoryMod = await import(/* @vite-ignore */ emscriptenJsURL);
    const createModule = factoryMod.default;
    if (typeof createModule !== "function") {
      throw new Error("XSYSTEM35_FACTORY_INVALID");
    }

    const args = [
      "-savedir", "/save",
      "-ttfont_gothic", "/fonts/font.ttf",
      "-ttfont_mincho", "/fonts/font.ttf",
    ];
    if (textEncoding === "sjis" || textEncoding === "gbk" || textEncoding === "auto") {
      args.push("-encoding", textEncoding);
    }
    const playlist = files.find(f => /(?:^|\/)playlist\.txt$/iu.test(f.path));
    if (playlist) {
      args.push("-playlist", `/game/${playlist.path}`);
    }

    const moduleConfig = {
      arguments: args,
      canvas,
      shell,
      mainScriptUrlOrBlob: emscriptenJsURL,
      locateFile: (path) => {
        if (path.endsWith(".wasm")) return wasmURL;
        if (path.endsWith(".js")) return emscriptenJsURL;
        return path;
      },
      print: () => {},
      printErr: (text) => {
        if (text && !/^\s*$/.test(text)) {
          console.warn("[xsystem35]", text);
        }
      },
      onAbort: (reason) => {
        reportFailure(new Error(`XSYSTEM35_ABORT: ${String(reason)}`));
      },
      onRuntimeInitialized: () => {
        mod = moduleConfig;
        ipcPtr = mod._retrom_content_init_shared();
        dataPtr = mod._retrom_content_data_ptr();

        for (const file of files) {
          const pathPtr = mod.stringToNewUTF8(file.path);
          const sizeLo = file.sizeBytes >>> 0;
          const sizeHi = Math.floor(file.sizeBytes / 4294967296) >>> 0;
          mod._retrom_content_add_file(pathPtr, sizeLo, sizeHi);
          mod._free(pathPtr);
        }

        const fontPtr = mod._malloc(fontBytes.byteLength);
        mod.HEAPU8.set(fontBytes, fontPtr);
        mod._retrom_set_font_bytes(fontPtr, fontBytes.byteLength);
        mod._free(fontPtr);

        if (soundfontBytes && soundfontBytes.byteLength > 0) {
          const sfPtr = mod._malloc(soundfontBytes.byteLength);
          mod.HEAPU8.set(soundfontBytes, sfPtr);
          mod._retrom_set_soundfont_bytes(sfPtr, soundfontBytes.byteLength);
          mod._free(sfPtr);
        }

        if (textHookBytes && textHookBytes.byteLength > 0 && typeof mod._retrom_set_text_hook_bytes === "function") {
          const hookPtr = mod._malloc(textHookBytes.byteLength);
          mod.HEAPU8.set(textHookBytes, hookPtr);
          mod._retrom_set_text_hook_bytes(hookPtr, textHookBytes.byteLength);
          mod._free(hookPtr);
        }

        for (const entry of store.entries()) {
          const pathPtr = mod.stringToNewUTF8(entry.path);
          const len = entry.bytes.byteLength;
          const bufPtr = len > 0 ? mod._malloc(len) : 0;
          if (len > 0) mod.HEAPU8.set(entry.bytes, bufPtr);
          mod._retrom_save_seed_file(pathPtr, bufPtr, len);
          mod._free(pathPtr);
          if (bufPtr) mod._free(bufPtr);
        }
      },
    };

    mod = await createModule(moduleConfig);
    await Promise.race([
      readyPromise,
      new Promise((_, reject) =>
        setTimeout(() => reject(new Error("XSYSTEM35_STARTUP_TIMEOUT")), 60_000),
      ),
    ]);
    focusCanvas();
  } catch (error) {
    await close();
    throw error;
  }

  const screenshot = async () => {
    if (!stopped && mod && typeof mod._retrom_host_request_screenshot === "function") {
      mod._retrom_host_request_screenshot();
      const deadline = performance.now() + 1500;
      while (performance.now() < deadline && !stopped) {
        const st = mod._retrom_host_get_screenshot_status();
        if (st === 2) {
          const ptr = mod._retrom_host_get_screenshot_ptr();
          const w = mod._retrom_host_get_screenshot_width();
          const h = mod._retrom_host_get_screenshot_height();
          const copy = ptr && w > 0 && h > 0 ? mod.HEAPU8.slice(ptr, ptr + w * h * 4) : null;
          mod._retrom_host_free_screenshot();
          if (copy) return await rgbaToPngBlob(doc, copy, w, h);
          break;
        }
        if (st === -1) {
          mod._retrom_host_free_screenshot();
          break;
        }
        await new Promise(r => setTimeout(r, 8));
      }
    }
    return await new Promise((resolve, reject) =>
      canvas.toBlob(
        blob => (blob?.size ? resolve(blob) : reject(new Error("PLAYER_SCREENSHOT_UNAVAILABLE"))),
        "image/png",
      ),
    );
  };

  return {
    frames: () => (mod && !stopped ? (mod._retrom_get_frame_count() >>> 0) : 0),
    status: () => store.status(),
    acknowledge: (rev) => store.acknowledge(rev),
    export: async () => store.export(),
    pause: async () => {
      if (mod && !stopped) mod._retrom_set_paused(1);
      await audio.pause();
    },
    resume: async () => {
      await audio.resume();
      if (mod && !stopped) mod._retrom_set_paused(0);
    },
    volume: (value) => audio.setVolume(value),
    screenshot,
    close,
  };
}

globalThis.retromXsystem35 = Object.freeze({abi, create});
