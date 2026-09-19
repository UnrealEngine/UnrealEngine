# Unreal Onboard

Unreal Onboard is a Toolbox plugin for running deployment packages locally. Open a
Boarding Pass link or choose a package from the catalog, review the flight plan,
then confirm to queue a run. The plugin runs `deploy.exe`, shows live output and
progress, and keeps a history of past runs.

## How it fits together

```text
CatalogEntry -> TravelPackage -> Journey -> leg execution
```

| Type | Purpose |
| --- | --- |
| [CatalogEntry](Domain/CatalogEntry.cs) | Display metadata and a reference to a package. |
| [TravelPackage](Domain/TravelPackage.cs) | The resolved payload and its declared legs. `BoardingPass` is the current package type. |
| [Journey](Domain/Journey.cs) | One confirmed run, with its own ID, flight-plan context, legs, state, and output. |
| [ILeg](Domain/ILeg.cs) | A step's flight-plan inputs and execution logic. `DeployLeg` runs `deploy.exe`. |

Catalog sources list entries and resolve packages. The current sources read local
files and Perforce manifests. When catalog identifiers collide, the first
registered source wins.

Each package declares its legs by `type`, `id`, `dependsOn`, and configuration.
[LegRegistry](Domain/LegRegistry.cs) matches each `type` to a registered class's
`[LegType]` key.

## Code map

| Location | Responsibility |
| --- | --- |
| [Domain/](Domain/) | Packages, journeys, leg contracts, output, and progress parsing. No file I/O. |
| [Execution/](Execution/) | The journey queue, execution, history, and Horde tool provisioning. |
| [Legs/](Legs/) | Leg implementations, currently `DeployLeg`. |
| [Sources/](Sources/) | Catalog sources and package parsers. |
| [Perforce/](Perforce/) | Workspace discovery for the deploy leg. |
| [UI/](UI/) | Views, view-models, and flight-plan windows. |
| [Theme/](Theme/) | Plugin-specific Avalonia resources. |

[UnrealOnboardPlugin](UnrealOnboardPlugin.cs) connects the plugin to Toolbox and
routes deep links. [ServiceCollectionExtensions](ServiceCollectionExtensions.cs)
registers its services.

## Journey lifecycle

[UnrealOnboardCoordinator](Execution/UnrealOnboardCoordinator.cs) runs one journey
at a time. For each run, it creates a
[JourneyExecution](Execution/JourneyExecution.cs) and awaits `RunAsync`.

- A new journey starts `Queued`. Its data folder and start time are created when
  execution begins.
- Legs run one at a time in dependency order. Duplicate leg IDs, missing
  dependencies, or cycles fail the journey before any leg runs. The first failed
  or cancelled leg stops the remaining legs.
- A running journey ends as `Completed`, `Failed`, or `Cancelled`. Terminal states
  cannot change. `TryTransition` returns `false` for an invalid transition.
- Cancelling a queued journey removes it from the queue without creating history.
  Cancelling a running journey signals its execution.
- Execution attaches once, while the journey is queued, and remains attached
  after the run ends. A journey loaded from history has no execution.

History uses the same `Journey` type. `Journey.FromRecord` restores its metadata,
context, and saved output from a terminal record. A saved `Running` record with
no live journey is reported as `Failed`.

## Output and progress

[OutputStore](Domain/OutputStore.cs) owns a journey's raw output and parsed progress.
Legs publish lines to it. The UI and the file writer subscribe to it. Loading
history seeds the store from `output.log`, using the same progress parser as live
output.

Both `Subscribe(callback)` and `SubscribeProgress(callback)` deliver the current
immutable snapshot immediately, then deliver a snapshot after every published
line. Progress callbacks also fire when a line leaves progress unchanged.

Callbacks run synchronously under the store lock. Keep them bounded, nonblocking,
and free of calls back into the store. Dispose subscriptions when consumers close.
After a run, the coordinator releases the journey from memory once all raw and
progress subscribers detach, provided it has a history entry. An open view or a
missing history entry can keep a completed journey in memory.

### Structured progress

`journey.Output.Progress` exposes an immutable
[OnboardProgressSnapshot](Domain/OnboardProgress.cs).

| Input or member | Contract |
| --- | --- |
| `step_list` / `Phases` | Phases follow definition order. IDs are protocol identifiers, not array indexes. Duplicate definitions retain the first label and position. |
| `bar` | Sets overall `Percent`. A known `step` completes earlier nonfailed phases and activates that phase, or completes it at 100 percent. Unknown steps do not create phases. |
| `step_failed` / `finished` | Failure and its message survive later progress. `finished` sets overall progress to 100 and completes nonfailed phases. Phase failure is independent of the journey's process outcome. |
| `Records` | An immutable, append-only sequence of typed phase, barstack, and attention records. Each `LineIndex` points to its raw line in `Output.Snapshot`. Consumers can track the count to process new records. |
| Barstack and attention records | Preserve IDs, parent phase IDs, category order, values, labels, and set/clear messages. The parser does not calculate barstack totals or attention display state. |

The parser recognizes protocol keys and validates their types. It does not require
`event_type`. Ordinary text, malformed JSON, and unknown or invalid records stay
in raw output without blocking later updates.

## Stored data

[JourneyPaths](Execution/JourneyPaths.cs) defines the files under the plugin's data
directory:

```text
journeys/<journey-id>/
  journey.json          Run metadata, state, times, and flight-plan context
  travel-package.json   Package payload, parsed again when history is opened
  output.log            One serialized OutputLine per line
  boarding-pass.json    Ticket written by the deploy leg for deploy.exe
```

The package and ticket currently contain the same source JSON, but have separate
uses. History reads `travel-package.json`. The deploy leg owns `boarding-pass.json`.

History is read from disk. Removing a completed journey's folder removes it from
history on the next refresh. Plugin settings live in `UnrealOnboard.json` under
the Toolbox data directory. Horde tools are cached under
`<plugin cache directory>/<toolId>/<deploymentId>/`.

## When changing the plugin

- Keep leg instances local to each flight-plan session. Register them as
  transient and resolve a fresh `LegRegistry` through its factory.
- Keep one `JourneyExecution` per run. The registered factory creates it for the
  coordinator.
- Compare journey IDs with `StringComparison.OrdinalIgnoreCase`, matching history.
- Use `AttachExecution`, `MarkStarted`, `MarkEnded`, and `TryTransition` to preserve
  lifecycle invariants.
