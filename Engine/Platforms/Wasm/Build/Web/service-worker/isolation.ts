// COOP/COEP injection for static hosts that cannot send them (Project Setting bInjectIsolationHeaders, `sw.js?isolate=1`).
import { HEADERS_ALL } from "../shared/contract.gen.ts";

/** Threads need SharedArrayBuffer, which needs a cross-origin isolated page. */
const ISOLATION_HEADERS = {
  "Cross-Origin-Opener-Policy": HEADERS_ALL["Cross-Origin-Opener-Policy"],
  "Cross-Origin-Embedder-Policy": HEADERS_ALL["Cross-Origin-Embedder-Policy"],
  "Cross-Origin-Resource-Policy": HEADERS_ALL["Cross-Origin-Resource-Policy"],
};

/** The page registers `sw.js?isolate=1` when its ue-sw-isolation meta is on. */
export const isolationRequested = (workerUrl: string): boolean =>
  new URL(workerUrl).searchParams.get("isolate") === "1";

export interface IsolationFacts {
  readonly url: string;
  readonly mode: string;
  readonly destination: string;
}

/** Only the game page itself and same-origin Worker scripts; other pages in scope (a stage at the site root) pass as is. */
export function needsIsolation(request: IsolationFacts, scope: string): boolean {
  const url = new URL(request.url);
  const scopeUrl = new URL(scope);
  if (url.origin !== scopeUrl.origin) {
    return false;
  }
  if (request.mode === "navigate") {
    return url.pathname === scopeUrl.pathname || url.pathname === `${scopeUrl.pathname}index.html`;
  }
  return request.destination === "worker" || request.destination === "sharedworker";
}

/** The response with the isolation headers. Opaque and CORS responses cannot be changed, so they pass as they are. */
export function isolate(response: Response): Response {
  if (response.type !== "basic" && response.type !== "default") {
    return response;
  }
  const headers = new Headers(response.headers);
  for (const [name, value] of Object.entries(ISOLATION_HEADERS)) {
    headers.set(name, value);
  }
  return new Response(response.body, { status: response.status, statusText: response.statusText, headers });
}
