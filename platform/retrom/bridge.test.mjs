import test from "node:test";
import assert from "node:assert/strict";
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
