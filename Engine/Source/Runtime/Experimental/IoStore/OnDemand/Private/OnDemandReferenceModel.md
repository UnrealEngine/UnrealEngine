# On-Demand reference model: pinning, the download context, and `NotInstalled`

This note explains how an on-demand (IAD/IAS) package becomes loadable, why a load can
fail as "not installed", and how that relates to the download context on a streamable
request. It exists because the failure mode is non-obvious: the data can be fully
present on disk and a load still reports "not installed".

If you are debugging a `StreamableManager::AsyncLoadNotInstalled` (especially with
`AttemptedDownload:true`) on on-demand content, start here.

## The core concepts

**On-demand chunks have two independent states.** Pinning only matters for on-demand
chunks — they are the only content stored in the install cache. Non-on-demand content
lives in installed pakchunks and never goes through this gate.

- **Resident** — the chunk's bytes are present in the on-demand install cache (CAS) on
  disk. Either freshly downloaded from IAS, or already cached from a prior session.
- **Referenced (pinned)** — a live reference is held on the chunk's entry in its
  container. Only referenced chunks count as "installed".

These are decoupled. A chunk can be **resident but unreferenced**: bytes on disk, but
nothing currently pins it.

**The package-store gate checks the pin, not the bytes.** When the async loader asks for
an on-demand package:

- not found in any mounted on-demand container -> `Missing`
- found AND referenced (or package streaming is enabled) -> `Ok`
- found but **not referenced** -> `NotInstalled`

Package streaming is disabled in shipping, so on a shipping client an unreferenced
on-demand package returns `NotInstalled` *even if its bytes are resident in the CAS*.
`NotInstalled` propagates through async loading and surfaces as
`StreamableManager::AsyncLoadNotInstalled`.

**`Missing` and `NotInstalled` are different and map to different errors.** Not found in
any container is `Missing`, which surfaces as a generic async load failure
(`AsyncLoadFailed`) — the package genuinely isn't in this build. Found-but-unreferenced
is `NotInstalled`, which surfaces as `AsyncLoadNotInstalled` — the package exists and is
on-demand-served but isn't currently pinned. Seeing `AsyncLoadNotInstalled` rather than
`AsyncLoadFailed` already tells you the content is present and the question is about the
pin, not about whether the asset shipped.

## Missing dependencies: on-demand install vs. regular load

`Missing` is not only "the top-level package isn't in this build" — it is also how on-demand
install reports a **missing dependency of a package that did ship**. This is a structural gap
between on-demand install and regular content access, and the two paths react to the *same*
dangling reference in opposite ways.

**Regular load treats a missing reference as intentional.** When the ordinary async-loading path
resolves an import to a package that was not cooked, it assumes the content was *intentionally*
stripped from this build — cooked out by a platform/feature gate, an optimization, or because it
became editor-only — and resolves the import to **null**. The load proceeds; a null reference is a
normal, expected outcome. Cooks routinely drop content and rely on this.

**On-demand install treats the same missing reference as a hard error.** On-demand install resolves
a package's whole dependency closure (it walks the referencing package's dependencies and installs
each — see `VisitPackageDependencies`) and must obtain every one. When a dependency is in no mounted
on-demand container, install cannot tell *"never cooked / intentionally absent"* apart from *"should
exist but is currently unreachable"*: on-demand content is by design not all resident, so "I can't
find it" is ambiguous. Unlike a local pakchunk — where absence is conclusive — the resolver cannot
prove intent, so it is conservative and fails. The unresolved dependency enters the `Missing` set,
is confirmed absent by the `DoesChunkExist` gate, and surfaces as `ChunkMissingError`, failing the
whole install.

**The asymmetry.** A build with a dangling dependency — a cooked asset that retains a reference to
an asset that was *not* cooked — loads cleanly through the regular path (the reference nulls) but
hard-fails through on-demand install (`ChunkMissingError`) for that exact same reference. The fault
is not "on-demand lost a chunk"; it is that on-demand install **cannot tolerate a dangling
dependency that regular loading silently absorbs.** It bites hardest where a referencing asset's
dependency closure is enumerated for install up front — GameFeature `AssetDependencyStreaming` and
the Verse / GameFeature dependency-install bundles (`/deps`): if any enumerated dependency was never
cooked, the install fails even though loading the same content the ordinary way would have nulled
the reference and carried on.

**Recognizing it (the inverse of the pin/`NotInstalled` class).** The fingerprint is the opposite of
the snapshot-lag class: the failure is `ChunkMissingError` / `Missing` (not `NotInstalled`); the
failing chunk has **no package name** and `DiscoveredChunks: 0` (it is in no container); the
*referencing* asset is cooked and present while the *dependency* is absent from the entire build —
confirm by looking up both in the container/dependency data: the edge is present, the target asset
is not. IAS fetch errors are zero because nothing was ever fetched (the chunk was never discoverable
to fetch). When you see this, the question is not IAX delivery or the pin — it is **why the
depended-on asset was not cooked** (an intentional strip the referencer should have dropped, or an
unintended cook gap). Route it to the content/cook owner, not to IAX core.

## The download context, and the invariant

A streamable request can carry a **download context** (download params -> a download
cache pin on the streamable handle). Its job is to *make the content present and pinned*
before the package load runs.

The conceptual chain to hold in your head:

- **`AttemptedDownload` in the log maps to "download params were attached"** — i.e. a
  download context was present on the request. It does **not** mean a download actually
  ran or completed.
- **Download params are supposed to pin the on-demand chunk.** The manager gates the
  package load on the download context: it requests the install (download + pin) first,
  and only starts the actual package load once the install reports success. Install
  failure completes the handle with the install error and does not fall through to the
  load.
- **Therefore `NotInstalled` should not come back for a request that was allowed to
  download.** A request carrying a download context that download-and-pins, then loads,
  should never reach the gate and find its own requested package unreferenced.

So **`NotInstalled` with `AttemptedDownload:true` is a broken invariant.** If you see it,
the question is: how did the install report success/complete without leaving the
requested package referenced and visible at the moment the gated load read the gate?

## Bulk data must be pinned with its package data (`InstallOnDemand` only)

An on-demand container is either `StreamOnDemand` or `InstallOnDemand`
(`EOnDemandContainerFlags`), and that distinction decides whether a package's *bulk data*
needs pinning at all.

**`StreamOnDemand` — bulk data resolves itself.** Chunks are fetched from IAS at read time,
so a later read of a package's bulk data satisfies itself when it happens. Nothing has to be
installed up front alongside the package data.

**`InstallOnDemand` — bulk data must be pinned by the install.** Here a chunk is only
readable while it is referenced in the install cache (the resident-vs-referenced distinction
above). So an install request that pins a package's package-data chunk **must also pin that
package's bulk-data chunks in the same container** — otherwise the package loads but its
bulk data does not.

**Why it has to happen up front, at install time.** A package's bulk data is not read during
the package load. It is read *later and independently*, through `FBulkData` / the I/O
dispatcher, by consumers that are not part of the async-loading path and carry no download
context and no install handle. The clearest case is render-asset LOD streaming
(`FStaticMeshStreamIn_IO` / `FSkeletalMeshStreamIn_IO` streaming mesh LODs, and texture mip
streaming): the streamer issues a raw chunk read for the bulk data whenever it decides it
wants a higher-detail LOD, with no knowledge of on-demand pinning. That consumer has no
opportunity to pin the chunk itself, so the pin must already be in place from the install
that made the package loadable. This is why the installer resolves each package's `BulkData`
and `MemoryMappedBulkData` chunk ids in addition to its package-data chunk and references
them all under the same content handle.

**The invariant.** For a package in an `InstallOnDemand` container, its package data and its
bulk data share a single pin lifetime: if the package is loadable, its bulk data must be
readable, and when the pin is released both become unreadable together.

**The failure signature when this breaks.** A bulk-data read of an unreferenced
`InstallOnDemand` chunk fails `EIoErrorCode::NotInstalled` — the same gate as the package
case, but reached through the bulk-data path rather than the package loader, so it surfaces
differently: `IOnDemandDevelopmentExtension::GetUnreferencedIoChunkStatus` reports it as an
unreferenced I/O chunk with chunk type `BulkData`, and the render-asset streamer reports a
stream-in failure "due to IO error" rather than `AsyncLoadNotInstalled`. Worse, the streaming
manager treats such a failure as *transient* and marks the mounted state dirty so it retries;
that only converges if something re-pins the chunk, so an unpinned bulk-data chunk produces
an unbounded retry loop and heavy log spam instead of a single error. Because this path is
not the package loader, there is no `ChunkMissingError` / "failed to resolve" line and IAS
fetch-error counters stay at zero — the bytes may be perfectly resident.

**Recognizing it (a third class).** This is distinct from the two classes above: not the
package-loader pin-visibility class (`AsyncLoadNotInstalled` on the requested package) and
not the dangling-dependency class (`ChunkMissingError` / `Missing`). The fingerprint is:
no async-load failure at all, but repeating render-asset "stream in failed due to IO error"
for the same asset, an unreferenced I/O chunk of type `BulkData` for a package that itself
loaded fine, zero IAS fetch errors, and no chunk-missing errors. When you see that, the
question is not delivery or the cook — it is **which install was supposed to pin this
package's bulk data and didn't**.

## Safe vs unsafe loads of on-demand content

The rule underneath all of this: **an on-demand package must be pinned before (or as part
of) loading it.** A load that does not guarantee the pin can hit the unreferenced gate and
fail `NotInstalled`. There are two *safe* ways to load on-demand content, and one *unsafe*
way:

- **Safe — streamable manager with download params.** The download context makes the
  manager install-and-pin first, then load (the install-then-load gating above). This is
  the download-context path.
- **Safe — manual install, then normal load.** Call `IoStore->Install` to pin the needed
  chunks yourself, and only then load them through the regular async-loading path. In
  other words, the ordinary async-loading path is made safe for on-demand content by a
  preceding `Install` that pins it. The pin can come from this request or from any other
  live pin on the same chunks.
- **Unsafe — bare async load.** Engine code loads an on-demand package through the regular
  async-loading path with no download params and no preceding `Install`. Nothing
  guarantees the chunk is referenced, so whether it works is incidental — it succeeds only
  if the content happens to be pinned for some other reason, and fails `NotInstalled`
  otherwise. An unsafe load is a latent bug in the calling code regardless of whether it
  happens to work today.

This is the conceptual fork behind the `AttemptedDownload` triage step below: `true` means
the caller used the download-context safe path (so a `NotInstalled` is the engine-side
broken invariant), while `false` typically means an unsafe bare load (the calling code is
the bug).

## Dev mode — detecting unsafe loads

Dev mode (`iax.devmode`) is a non-shipping diagnostic that exists to **catch unsafe loads
of on-demand content from engine code**. Untangle it into three separate ideas:

- **What it is, structurally.** A dev build carries *both* representations of the
  on-demand content on disk — the `.uondemandtoc` and a corresponding resident `.utoc` —
  and dev mode mounts both at the same time. Normally that is not allowed: on-demand
  content is served through the on-demand toc, and a shipping build doesn't even contain
  the companion `.utoc` (see "why this is development-only" below). Dev mode deliberately
  mounts both so the same content is reachable two ways.
- **What it detects.** When an on-demand package is loaded *unsafely* (it reaches the gate
  unreferenced, with no pin behind it), dev mode recognizes that as a violation and
  captures a callstack and debugging information identifying the offending load — so the
  unsafe caller can be found and fixed.
- **Why it mounts both tocs.** Detection alone would still fail the load. Instead of
  failing, dev mode falls back to loading the **non-on-demand copy from the `.utoc`** so the
  client keeps running. The simultaneous mount is what makes that fallback possible: the
  `.utoc` provides a resident copy to satisfy the load after the unsafe access is flagged.

So dev mode is the inverse of the safe-load invariant: the invariant says "pin before you
load"; dev mode is the tool that finds code which doesn't, reports it, and keeps the
client alive by serving the installed copy.

**Why this is development-only.** The fallback needs a resident, non-on-demand copy of the
content — the `.utoc` — present on disk alongside the on-demand toc. Shipping builds do not
include that companion `.utoc`: carrying a full local copy of on-demand content would
roughly double its on-disk size and defeat the entire point of on-demand delivery (keeping
that content *out* of the installed build). So in shipping there is no fallback copy to
serve, and an unsafe load simply fails `NotInstalled`. This is why a bug can be invisible
in a dev build (silently falling back to the `.utoc`, possibly with a logged warning) yet
hard-fail on a shipping client — the dev build has the redundant copy, the shipping build
deliberately does not.

## How that invariant can break

The install pins resolved chunks and then notifies the package store before invoking the
completion callback that re-enters the load; that ordering on the single completion path
is correct. The fragile part is how the package store **observes** the pin.

The known failure: the gate read a **cached snapshot** of which chunks were referenced,
refreshed lazily and coalesced behind a single dirty flag, instead of reading the live
reference state. Two ways the snapshot lagged a completed pin:

- the "refresh referenced packages" request could be silently dropped when a broader
  refresh was already pending (common at boot / first locker open);
- the refresh consumed its dirty token before it rebuilt and published the snapshot, and
  the token was shared across the whole backend, so a concurrent gated read could observe
  the pre-pin snapshot.

Net effect: a genuinely installed, pinned, resident on-demand package could read
`NotInstalled` for a one-shot async load. Because the load is one-shot it failed
permanently for that request; a *new* request (e.g. a UI hover re-request) ran after a
later refresh published the pin and succeeded — the classic "it's broken until I hover
over it, then it sticks" symptom.

The robust fix is for the gate to **read the live per-chunk reference state directly**
rather than a cached snapshot, so a completed pin is always visible to the next gated
read and the transient window cannot exist. Prefer that model; if you find code reading a
cached/snapshotted view of references here again, treat it with suspicion.

## What does NOT cause this (ruled out, so you don't re-investigate)

**Install-cache defragmentation / eviction does not produce a transient `NotInstalled`
for a referenced chunk.** Defrag relocates a chunk's bytes by writing the new location
into the lookup *before* deleting the old block, and in-flight reads hold the block open,
so a lookup never sees the chunk absent mid-relocation. A *failed* defrag is a global
critical error that resets the whole cache on next boot — it does not silently drop one
chunk to "not installed" in-session, and it would show up in cache/HTTP error counters
rather than as a clean `NotInstalled` with zero fetch errors. So when you see the
snapshot-lag fingerprint below (resident bytes, zero fetch errors, hover fixes it), defrag
is not the cause — look at the reference/pin visibility, not the CAS.

Likewise, eviction only targets *unreferenced* blocks and only under cache pressure;
releasing a reference does not synchronously purge the bytes. A chunk can sit resident
-but-unreferenced for a long time, which is exactly the state the pin gate (not eviction)
adjudicates.

## Symptom fingerprint (snapshot-lag / pin-visibility class)

- failing object is the **top-level requested package itself** (no import / dependency
  "not installed" lines);
- IAS HTTP shows no fetch errors or retries (the bytes were resident — not a delivery or
  cook problem);
- no chunk-missing / "failed to resolve chunk" errors (the chunk genuinely exists);
- intermittent and bursty under fast UI churn (many concurrent loads), self-clearing;
- a re-request (hover, re-open) succeeds.

## Triage checklist for `AsyncLoadNotInstalled` on on-demand content

1. Is the failing object the **top-level** requested package, or an import? Top-level
   with no import lines points at the pin/gate, not a dependency-coverage gap.
2. Are IAS fetch errors/retries zero? If so the bytes were resident — the failure is the
   pin/gate, not delivery or cook.
3. Is `AttemptedDownload` true or false?
   - **true** -> the caller used the streamable-manager safe path (a download context was
     attached); `NotInstalled` is the broken invariant above (download-and-pin should have
     made it loadable), so look engine-side.
   - **false** -> likely an *unsafe load*: the caller issued a bare async load with no
     download params and no preceding `Install`. The fix is on the caller — use a
     download-aware load (and retain the handle for the request's lifetime), or `Install`
     the chunks to pin them before loading.
4. Does the gate read the **live** reference state, or a cached snapshot? A cached/
   snapshotted view is the historical root cause of the transient `NotInstalled`.
5. To hunt an *unsafe load* deliberately, enable dev mode (`iax.devmode`) on a non-shipping
   build: it flags unsafe on-demand loads with a callstack (then falls back to the `.utoc`
   so the client keeps running). A bug that only hard-fails in shipping but silently works
   in dev is the signature of an unsafe load being masked by the dev-mode fallback.

## Key files (this directory unless noted)

- `OnDemandPackageStoreBackend.cpp` — the gate (package status from the reference state);
  also where dev mode overrides the status for an unreferenced package.
- The on-demand development extension (`IOnDemandDevelopmentExtension` and its
  implementation) — dev mode's detection of unsafe loads and the `.utoc` fallback.
- `OnDemandContentInstaller.cpp` — install completion: pin resolved chunks, notify the
  package store, then invoke the completion callback that re-enters the load.
- `OnDemandInstallCache.cpp` — the CAS (resident bytes), pinning, purge/defrag.
- `OnDemandIoStore.{h,cpp}` — the container, the per-chunk reference state, and whether
  package streaming is enabled.
- `Engine/Source/Runtime/Engine/Private/StreamableManager.cpp` — download-context gating
  (install-then-load), and where `AttemptedDownload` / `AsyncLoadNotInstalled` originate.

## Contributing — this is a living note

This is a living document. If you find it while investigating the on-demand system and
you learn something that isn't captured here — another concept, invariant, relationship,
or failure mode — please add it. The goal is that the next person (or AI) debugging this
system starts with the context already written down instead of rediscovering it. Don't
treat it as finished; grow it as the system's behavior becomes clearer.

This note captures **concepts and invariants** — how the pieces relate and what should
always be true — so it stays correct as the code moves around it. When adding to it:

- Describe behavior, relationships, and invariants. Explain *why* something happens and
  what should hold, not exactly where it happens.
- Do **not** include line numbers, changelist numbers, branch names, or dates. These go
  stale and make the note misleading. Refer to functions, types, and concepts by name
  instead — those survive refactors.
- Keep historical bugs as *conceptual* lessons ("the gate read a cached snapshot instead
  of the live reference, which could lag a pin"), not as pointers to a specific fix CL or
  branch. The lesson is what's reusable; the CL is not.
- If you find yourself wanting to cite a precise location, that detail probably belongs in
  a code comment at that location (also kept generic), not here.
