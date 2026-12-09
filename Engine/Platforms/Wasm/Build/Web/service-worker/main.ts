// Service worker entry point: builds the worker's Io from its globals and wires the events to the data cache.
import type { WorkerToPage } from "../shared/messages.ts";
import type { Io } from "./io.ts";
import { isolationRequested } from "./isolation.ts";
import { cacheName } from "./store.ts";
import { DataCache } from "./worker.ts";

declare const self: ServiceWorkerGlobalScope;

const scope = self.registration.scope;
const name = cacheName(new URL(scope).pathname);

const hex = (digest: ArrayBuffer): string =>
  [...new Uint8Array(digest)].map((b) => b.toString(16).padStart(2, "0")).join("");

const io: Io = {
  scope,
  cacheName: name,
  fetch: (input, init) => fetch(input, init),
  openCache: async (create) => (create || (await caches.has(name)) ? caches.open(name) : undefined),
  deleteCache: async () => {
    await caches.delete(name);
  },
  unregister: async () => {
    await self.registration.unregister();
  },
  windows: () => self.clients.matchAll({ type: "window", includeUncontrolled: true }),
  isWorkerClient: async (id) => (await self.clients.get(id))?.type === "worker",
  postTo: (clientId: string, message: WorkerToPage) => {
    void self.clients.get(clientId).then((client) => client?.postMessage(message));
  },
  claim: () => self.clients.claim(),
  estimate: () => self.navigator.storage.estimate(),
  digest: async (bytes) => hex(await crypto.subtle.digest("SHA-256", bytes)),
  now: () => Date.now(),
  later: (run, ms) => {
    setTimeout(run, ms);
  },
};

const dataCache = new DataCache(io, isolationRequested(self.location.href));

self.addEventListener("install", () => void self.skipWaiting());

self.addEventListener("activate", (event) => {
  event.waitUntil(self.clients.claim());
});

self.addEventListener("message", (event) => {
  const source = event.source;
  if (source instanceof WindowClient) {
    event.waitUntil(dataCache.onMessage({ id: source.id, url: source.url }, event.data));
  }
});

self.addEventListener("fetch", (event) => {
  // waitUntil throws once the event has ended; a load started late has nothing left to hold.
  const hold = (work: Promise<unknown>): void => {
    try {
      event.waitUntil(work.catch(() => undefined));
    } catch {
      /* the event is over */
    }
  };
  const answer = dataCache.onFetch(event.request, event.clientId, hold);
  if (answer) {
    event.respondWith(answer);
  }
});
