# Unreal Onboard (Toolbox Plugin) — Architecture

An [`IToolboxPlugin`](../IToolboxPlugin.cs) that re-implements Unreal Onboard's Slack→deploy loop
client-side: a developer clicks a Boarding Pass link (or browses a catalog), reviews a pre-filled
flight-plan form, confirms, and watches `deploy.exe` run with live output — no server round-trip.

This file is the durable architecture record for the plugin. It lives here, in the depot, deliberately —
the SDD design/plan documents this architecture was built against live in a separate planning workspace
that does **not** travel with this code. If you're reading this on a fresh checkout with no `.sdd/` folder
in sight, this file is the source of truth. Keep it current as the code changes.

## The domain pipeline

```
ingest (pluggable sources)        resolve              declare + run
CatalogEntry ───────────────► TravelPackage ──────► Journey ─────► leg execution
{id, label, ref}                {id, rawJson,          {legs, state,   one compiled class
 file source (drops)             legs: [{type, id,       output}       per declared {type}
 P4 source (manifest)             dependsOn, config}]}                 (deploy leg → deploy.exe)
```

| Type | What it is |
|---|---|
| `CatalogEntry` | A lightweight catalog row — identifier, display metadata, a `PackageRef` fetch reference. Sources expose catalogs (list + resolve), not path fetchers. First-registered source wins on identifier collision. |
| `TravelPackage` | The resolved package: identifier, raw JSON, and a **declared `legs` array** (`{type, id, dependsOn, ...config}` per leg). `BoardingPass` is the Perforce-sourced kind. Opaque beyond its display metadata and declared legs — the raw ticket is written to the journey folder and handed to `deploy.exe` unchanged. |
| `Journey` | See below — the unit of confirmed, running-or-run work. |
| Leg type | A compiled, DI-registered C# class (`Legs/DeployLeg.cs` today) implementing `ILeg`, selected by an exact `[LegType]` key match against a package's declared `type` string — never a poll or capability probe. |

## Code map and development constraints

| Folder | Contents |
|---|---|
| `Domain/` | Data and business rules with no file IO, logging, or infrastructure dependencies. |
| `Execution/` | Infrastructure-backed implementations, journey execution/history, and Horde tool provisioning. |
| `Legs/` | One compiled `ILeg` implementation per declared leg type. |
| `Sources/` | Catalog sources and package parsers. |
| `Perforce/` | Perforce workspace discovery used by the deploy leg. |
| `Theme/` | Plugin-specific Avalonia resources. |
| `UI/` | Avalonia views and view-models. |

- Register leg implementations and `JourneyExecution` as transient. Each instance belongs to one flight-plan
  session or journey run.
- Compare journey ids with `StringComparison.OrdinalIgnoreCase`, matching `JourneyHistoryStore`.
- Enforce lifecycle invariants with guards such as `Journey.AttachExecution`, `MarkStarted`, and `MarkEnded`.
  Keep comments limited to non-obvious constraints and decisions.

## Journey: the same type, live or loaded

`Domain/Journey.cs` is always constructed the same way, whether it's a journey just confirmed or one
re-opened from history days later. There is **no separate "reconstructed" type** — a design that used to
exist and was deliberately removed (see "What changed" below).

- `new Journey(id, displayName, pass, context, legs)` — the confirm-time path (`FlightPlanViewModel`).
  Starts `Queued`, no execution attached, empty output.
- `Journey.FromRecord(record, pass, legs, output)` — the load-from-disk path
  (`UnrealOnboardCoordinator.LoadPastJourney`). Reads its id/display name/times/state straight off a persisted
  `JourneyRecord`, its output pre-seeded from `output.log` (read once, by the caller — the domain layer
  reads no files itself). Only ever constructs a journey in a **terminal** state; a record that thinks
  otherwise is either a live journey (never reaches this path) or a bug.

A `Journey` carries:

| Member | Notes |
|---|---|
| `State` | `Queued → Running → {Completed, Failed, Cancelled}`, enforced by `TryTransition` — an illegal move (e.g. `Completed → Running`) is silently rejected, not thrown. |
| `Execution` | `IJourneyExecution?` — present only while a run is actively driving this journey. `null` for a queued-but-not-yet-started journey and for anything loaded from history. Attached exactly once (`AttachExecution` throws on a second attach, and throws if the journey isn't `Queued`). |
| `CreatedAt` / `EndedAt` | Stamped by the execution as the run starts/ends, or read back from a loaded record. Ordinary persisted journey data, not reconstruction-specific — they live here for the same reason `Id`/`DisplayName` do. |
| `Output` | An `OutputStore` — see below. Always present, whether live or loaded. |

**Execution as a progressive enhancement, not a required part of the type:** a `Journey` is the container
(package, legs, context, state, output); `IJourneyExecution` is the optional thing that's actively driving
it forward. This is why loading a past journey needs no special type — it's a `Journey` that simply never
had (or no longer has) an execution attached.

## Running a journey: `JourneyExecution`

`Execution/JourneyExecution.cs` is a **per-run instance** — one is constructed for each journey that
starts running, and it self-attaches (`journey.AttachExecution(this)`) as the last step of its own
constructor. It is not a shared singleton and holds nothing keyed by journey id; the journey it runs *is*
its state.

```
UnrealOnboardCoordinator.StartNextIfIdle()
  → construct JourneyExecution(journey, appDirectories, logger)   [self-attaches]
  → await execution.RunAsync(CancellationToken.None)
      → journey.MarkStarted(now); write journey.json (Running)
      → journey.TryTransition(Running)
      → run legs in DependsOn order (Kahn's algorithm), fail-fast on the first non-Completed result
      → journey.MarkEnded(now); journey.TryTransition(outcome); write journey.json (terminal)
  → RunAsync returns — completion is the awaited Task, there is no separate completion event
```

`IJourneyExecution` itself is deliberately small — `RunAsync` and `Cancel`, nothing else. It went through
two other shapes during development (an `OutputAppended` event, then `AttachOutputReader`/
`DetachOutputReader`) before landing here once output moved off it entirely — see the next section.

**Cancellation** is the execution's own signal (`Cancel()`), not something the orchestrator manages a
`CancellationTokenSource` for. `UnrealOnboardCoordinator.Cancel(id)` either signals the running execution or,
for a still-queued journey with none attached yet, transitions it straight to `Cancelled`.

## A journey's output: a store, not a coordinator concern

`Domain/OutputStore.cs` is the one place a journey's output lives, and every consumer — live or historical
— reads it identically: `journey.Output.Subscribe(callback)`. There is no branch anywhere on "is this
journey currently running."

```mermaid
flowchart LR
    subgraph Producer
        Leg["Leg.ExecuteAsync"] -->|Publish| Store["Journey.Output<br/>(OutputStore)"]
    end
    Store -->|"subscribe: get snapshot now,<br/>then every future one"| FileWriter["File-writer subscriber<br/>(buffered, own backpressure)"]
    Store -->|"subscribe"| ViewModel["JourneyViewModel<br/>(live or loaded — same path)"]
```

- **One producer, N single-purpose subscribers.** `Publish`/`Subscribe` share one cheap, in-memory-only
  lock — never a disk read inside it. `Subscribe` synchronously hands the caller the current snapshot and
  registers them for every future one, as one atomic step (the same shape as a Svelte store). This is what
  makes the "attach mid-stream" case race-free without any counter, ordinal, or lock spanning a file read:
  the disk writer is just another subscriber, with its own private buffering — never special-cased inside
  `Publish`.
- **A finished, unwatched journey is released from memory.** `UnrealOnboardCoordinator` calls
  `journey.Output.WhenIdle(() => Release(journey))` right after a run ends. If nothing's subscribed (the
  file-writer already detached at run-end), it releases immediately; if someone's still viewing it, release
  waits for their subscription to dispose. A released journey isn't gone — it's just not held in memory;
  reopening it goes through the exact same `LoadPastJourney` path as any other historical journey.
  (Known, accepted residual: a settings window left open all day keeps every journey run during that
  session alive, since each list row's own view-model is itself a subscriber for as long as it's listed.
  Bounded by one sitting, not by app uptime.)

**Two earlier designs for this were built, tested, and discarded** before the store landed — if you're
about to touch this code and find yourself reaching for a lock spanning a disk read, or a per-line ordinal,
you are very likely re-discovering one of them:
1. *Disk as sole store, attach = flush-then-read-then-subscribe.* Looked race-free by ordering alone; a
   leg's background I/O thread can publish between the read and the subscribe, since nothing serializes
   the two.
2. *A counter-based backfill trim on `IJourneyExecution`.* Fixed the race, but kept output as an
   execution-only concern, forcing a *second* code path for a loaded (non-executing) journey to read
   `output.log` directly — more machinery than the problem needed, and it's what the current design
   replaced.

## Storage layout

```
<data dir>/
  journeys/<journey-id>/          created when a journey starts running (not when it's enqueued)
    journey.json                  the JourneyRecord — id, display name, times, status, flight-plan context
    travel-package.json           the resolved package's catalog data, re-parsed on load
    output.log                    line-per-JSON-object output, written by JourneyExecution's file-writer subscriber
    boarding-pass.json            this run's copy of the deploy ticket (deploy-leg-owned, never read on reload)
  UnrealOnboard.json               plugin settings: favorites, Discover panel state, deploy-tool identity/pin
<cache dir>/
  <toolId>/<deploymentId>/         Horde-provisioned sub-tools (deploy.exe), via IHordeToolService
```

Files on disk are the truth for journey history — deleting a journey's folder removes it from the view.
`travel-package.json` and `boarding-pass.json` are two distinct entities sharing origin bytes: the former is
read back on reload (to re-derive label/facets/output), the latter is deploy-leg-owned and never read again
after the run that wrote it.

## What changed, and why (for anyone diffing against an older checkout)

If you're comparing this tree against a much older one and wondering where `JourneyRunner` or
`ReconstructedJourney` went:

- **`JourneyRunner`** (a shared, DI-singleton service that drove every journey run and kept its own
  `_current`/`_logs` bookkeeping) is gone. `JourneyExecution` replaced it — one instance per run, no
  shared state to key by id.
- **`ReconstructedJourney`** (a separate type for a journey loaded from history, forcing `JourneyViewModel`
  to carry two constructors) is gone. `Journey.FromRecord` produces a genuine `Journey`.
- **A journey's output used to live partly in an in-memory buffer, partly on disk**, with the buffer
  evicted after a run finished — three effective states for a caller to reason about. `Journey.Output`
  collapses this to one store, seeded once, read the same way regardless of liveness.
