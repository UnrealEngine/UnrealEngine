---
name: ConcertSyncTest
purpose: 'Automation and spec tests exercising `ConcertSyncCore` / `Client` / `Server` end-to-end: replication authority, muting, frequency throttling, history editing, restore, and property selection.'
status: production
status_remark: 'test-only module; the "public API" here is the tests, not headers'
---

## Usage Notes

- This module has no consumable API. It links against every sync module (Core, Client, Server) plus `Concert` and `Engine`, wires up in-process client/server fixtures, and drives them through scripted scenarios.
- Test specs (`*.spec.cpp`) are BDD-style and are the primary source of truth for expected replication behavior — grep here first when a wire-format or authority behavior is unclear rather than reading implementation.
- Fixtures build a real `UWorld` (`ReplicatedTestWorld`), start client + server on loopback, and step them. Any change that adds asynchronous work to the sync path must remain observable through these fixtures or add a step-forward hook — do not add "wait for real wall-clock time" waits.

## Testing

- Layout mirrors the systems under test: `Database/`, `HistoryEdition/`, `LabelRemapping/`, `Muting/`, `Replication/{Bugs,Components,Restore,Stream,UI}/`.
- Base classes: `SendReceiveWorldTestBase`, `SendReceiveObjectTestBase`, `ChangeStreamsTestBase` — extend the closest match rather than assembling a bare client/server from scratch, or the coverage of session-lifecycle edge cases silently regresses.
- Bug-regression tests live under `Replication/Bugs/`; keep one file per bug, named after the ticket, so the coverage matrix is greppable.

## Dependencies

- Private: every sync module. Public surface is intentionally empty; nothing outside this module should link against it. If a helper is needed by a test in a sibling test module, promote it to `ConcertSyncCore` or add a shared `TestUtilities` module — do not depend on this one.

## Adding new code

- New replication behavior needing coverage? Add a spec under the folder that names the subsystem (`Replication/Components/`, `Muting/`, ...).
- New authority rule / conflict shape? Extend the existing authority spec first; if a new fixture is genuinely required, subclass `SendReceiveWorldTestBase`.
- Reproducing a bug? Add a file to `Replication/Bugs/` named after the ticket; keep production code changes and the regression test in the same CL.

## See also

- `../../ConcertSyncCore/README.md`, `../../ConcertSyncClient/README.md`, `../../ConcertSyncServer/README.md` — the systems under test.
