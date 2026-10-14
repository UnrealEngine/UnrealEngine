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
| [ILeg](Domain/ILeg.cs) | A step's execution contract. `DeployLeg` runs `deploy.exe` from accepted input. |
| [ILegEditor](UI/ILegEditor.cs) | A form section. `DeployLegViewModel` owns editable deploy fields. |
| [OnboardInputDraft](Domain/OnboardInputs.cs) | Supplied values, resolved package, user availability, and specific workspace review. |

Catalog sources list entries and resolve packages. The current sources read local
files and Perforce manifests. When catalog identifiers collide, the first
registered source wins.

Each package declares its legs by `type`, `id`, `dependsOn`, and configuration.
[LegRegistry](Domain/LegRegistry.cs) matches each `type` to a registered class's
`[LegType]` key.

## Code map

| Location | Responsibility |
| --- | --- |
| [Domain/](Domain/) | Packages, input descriptions and preparation, journeys, leg contracts, output, and progress parsing. |
| [Execution/](Execution/) | The journey queue, execution, history, and Horde tool provisioning. |
| [Legs/](Legs/) | Leg implementations, currently `DeployLeg`. |
| [Sources/](Sources/) | Catalog sources and package parsers. |
| [Perforce/](Perforce/) | Workspace discovery for the deploy leg. |
| [UI/](UI/) | Views, view-models, and flight-plan windows. |
| [Theme/](Theme/) | Plugin-specific Avalonia resources. |

[UnrealOnboardPlugin](UnrealOnboardPlugin.cs) connects the plugin to Toolbox and
routes deep links. [ServiceCollectionExtensions](ServiceCollectionExtensions.cs)
registers its services.


## Runtime and input contract

`AddUnrealOnboardRuntime(dataRoot)` registers the operation without `App`, windows,
view models, or a UI host. The caller supplies logging, `IHordeClientProvider`,
`IProcessRunner`, and `JsonConfig<PerforceConnectionSettings>`. The Perforce
environment defaults to the ambient environment. A caller can supply its own
`IPerforceEnvironment` before registration.

`AddUnrealOnboardPresentation()` adds the desktop plugin, editors, and launcher.
`AddUnrealOnboardPlugin()` combines both registrations for the existing desktop.
All registrations use the same coordinator and data layout. Dispose the service
provider asynchronously to drain accepted work and provider cleanup.

Use the coordinator's shared input path:

1. Call `DescribeInputsAsync(identifier, ct)` to resolve the package once.
2. Retain the returned `Draft`. Supply known values or collect missing user input.
3. Call `PrepareAsync(draft, ct)` to validate the copied draft and current prerequisites.
4. If preparation returns `Ready`, immediately call `Accept(prepared, ct)`.
5. Retain the returned journey ID. Await `WaitForCompletionAsync(id, ct)` for its result.

Preparation returns `InputRequired`, `ReviewRequired`, `AuthenticationRequired`,
or `ValidationFailed` when a requirement prevents acceptance. Requirements carry
field names, service names, and recovery actions where available. Preparing a
request does not enqueue deployment. If the caller collects more input or pauses
for a review, prepare the edited draft again.

`Accept` checks cancellation, runtime ownership, shutdown, and prior consumption
under the queue gate. A prepared value can create only one journey. The runtime
copies accepted context and declarations. A later form edit, settings change, or
snapshot mutation cannot change accepted inputs. Execution can write separate
output keys for later steps.

### Built-in values and defaults

Built-in values use `draft.Values`. Package parameters use `draft.Parameters` and
the types declared by `BoardingPassParameters`. Missing dictionary keys request
defaults. An explicit null or empty value remains explicit and is validated.

| Name | Rule |
| --- | --- |
| `port` | Use supplied input, a selected workspace connection, or the Perforce environment. |
| `user` | Use supplied input, a selected workspace connection, or the Perforce environment's user resolution. |
| `client` | Use the supplied name or selected workspace. New-workspace discovery can suggest a unique name from the user, machine, and stream. |
| `root` | Use the supplied path or selected workspace root. New-workspace discovery can suggest a folder from current local drive space and workspace locations. |
| `workspace` | Select an existing workspace by name. Review its current details before reuse or a stream change. |
| `stream` | Derived from the package. This field is descriptive and cannot override the ticket. |
| `toolId` | Use supplied input or the configured deploy tool. A nonblank package-declared value overrides either. |
| `pinnedDeploymentId` | Use the supplied pin or configured default, independently from the tool ID. A nonblank package-declared pin overrides either. Null selects the latest deployment. |

Descriptions include types, labels, allowed options, defaults, effective values,
value sources, and validation errors. Machine-dependent suggestions require live
discovery. Do not copy one machine's suggested path into general help text.
Package parameters retain their literal argument names and existing substitution
rules. Unknown names, invalid types, disabled options, and password parameters
cannot be accepted. Password values cannot be passed securely to this deploy tool.

The UI calls the same preparation method. It checks its form revision immediately
before synchronous acceptance. Workspace changes require a fresh review. Deploy
checks the accepted workspace again after tool provisioning and before launch.

### User input and unattended requests

`Unattended` defaults to false and describes user availability. It is independent
of whether the caller has a desktop UI. The runtime returns requirements and does
not collect input. An attended caller can ask through chat or another input
channel. `FlightLauncher.ShowFlightPlanAsync` accepts the same draft as a prefill
and returns the edited draft or accepted journey ID. Cancelling the form creates
no journey.

With `Unattended = true`, supplied values and resolved defaults must be sufficient.
Horde provisioning isolates its authentication state from attended sign-in and
uses noninteractive credentials. A pinned cached tool can run
without Horde access. Missing credentials, denied access, connectivity failures,
and missing tools remain distinct failures when the provider supplies that evidence.

An unattended child receives standard-input EOF. Toolbox checks the current deploy
reserve of 32 GiB and monitors available workspace volume space during execution.
If space falls below that reserve, Toolbox reports a resource requirement after
contained process cleanup. The workspace can be partially changed. Free space,
then prepare a new request. Attended execution retains the child's recovery behavior.

### Retry, cancellation, and completion

`CreateRetryDraft(journey)` restores a failed or cancelled journey's saved package
and recognized nonsecret inputs. It does not load the current catalog package or
copy execution output into a new request. Prepare the draft again to validate the
current workspace and prerequisites. Acceptance creates a new journey ID.

Cancelling a wait or disposing an output subscription does not cancel accepted
work. Use `CancelAsync(id, ct)` for explicit cancellation and awaited cleanup.
`StopAsync()` rejects new acceptance, cancels queued and running work, and awaits
underlying provider operations and final write attempts. Repeated stop calls are safe.

`JourneyResult` becomes available after process disposal, output flushing, and
final persistence attempts. `Persistence` reports `NotAttempted`, `Succeeded`, or
`Failed` separately from the operation outcome. Failures name the affected file
and write operation. A queued cancellation has a session result without a history
folder. Accepted results remain available for the lifetime of the runtime.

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
- Cancelling a queued journey removes it from the runnable queue without creating history.
  Its result remains available during the runtime session. Cancelling a running journey signals its execution.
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

`Subscribe(callback)` and `SubscribeProgress(callback)` deliver immutable snapshots
through one bounded pending snapshot per consumer. Delivery can combine updates.
Read the full snapshot and track the consumed line count when every line matters.
A slow or throwing consumer does not block acceptance, completion, or the next run.

Internal `SubscribeInline` and `SubscribeProgressInline` serve trusted UI and
persistence adapters. These callbacks run under the store lock. Keep them bounded
and free of blocking work. UI adapters marshal their buffered snapshots to Avalonia.
Dispose subscriptions when consumers close. A subscription does not own execution.

Coordinator events signal snapshot changes and can combine updates across journey
IDs. Read `Active` and `History` after each signal. After completion, the coordinator
can release the full journey after its readers detach and history is available.
The retained terminal result remains available through `WaitForCompletionAsync`.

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
