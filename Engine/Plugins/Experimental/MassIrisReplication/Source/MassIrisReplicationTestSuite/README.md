---
name: MassIrisReplicationTestSuite
purpose: 'Automation tests for MassIrisReplication, exercising the net-profile builder and the INI-driven ReplicateOnce/exclusion classifier.'
status: experimental
status_remark: 'test-only module of the experimental MassIrisReplication plugin'
---

## Usage Notes

- This module ships no shippable code; its module-interface `.cpp` is an empty `IModuleInterface` stub, and there is no `Public/` surface. No other module should depend on it.
- Replication-specific test fragments are declared locally in `MassNetReplicatedOnceTestTypes.h` so the shared `MassEntityTestSuite` types stay untouched. Reuse the shared `FTestFragment_*` types from `MassEntityTestSuite` for the generic cases; add a new local type only when a test needs a specific UPROPERTY partition the shared set does not cover.

## Testing

- Cases live in `Private/`, written against the `AITestSuite` harness (`FAITestBase`/`FExecutionTestBase`, `IMPLEMENT_AI_INSTANT_TEST`), registered under `System.Mass.IrisReplication.ProfileBuilder.*`.
- Coverage is unit-level only: `FMassNetProfileBuilder` (`ScanFragment`, `ComputeSchemaId`, `BuildFromComposition`, slot layout) and `FMassNetReplicationExclusions::Parse`. There is no end-to-end client-server replication coverage here - the wire path, NetID binding, and Iris integration are exercised elsewhere.
- Two invariants are load-bearing and deliberately pinned: (1) the `SchemaId` must diverge when a field moves between the per-frame and initial-only partitions or when server/client exclusion config differs - the mechanism that turns an INI mismatch into a handshake reject instead of a silent buffer desync; (2) exclusion lookups are keyed by reflection names, with `Parse` accepting both prefixed and prefix-less authored forms. Changes to either must keep these tests green.
- The `Parse`-from-settings tests must first clear the CDO-inherited (live-project INI) lists on a freshly-`NewObject`ed `UMassIrisReplicationSettings`, or they can false-pass on real project entries. Several builder paths log warnings on the unhappy path (empty composition, non-POD field, conflicting exclusion entries); a test must register the matching `AddExpectedErrorPlain` or it fails on the logged error.

## Dependencies

- Depends on `MassIrisReplication` (the module under test) and `MassEntityTestSuite` (the shared `FTestFragment_*` types and `FExecutionTestBase`'s `EntityManager`), plus `AITestSuite` for the harness. These are intrinsic to a test suite and must never leak back into the `MassIrisReplication` runtime module.

## Adding new code

- Is the test exercising `MassIrisReplication` internals (builder, schema id, exclusion classifier)? Yes -> here. Testing generic `MassEntity` behavior -> `MassEntityTestSuite` instead. End-to-end replication over a real net connection is out of this module's scope.
- Does a new fixture fragment only make sense for replication scenarios? Add it to `MassNetReplicatedOnceTestTypes.h`. If it is broadly useful across Mass tests, promote it to `MassEntityTestSuite` rather than duplicating.
- Pinning a server/client divergence invariant? Build the `FMassNetFragmentFieldDesc`s by hand rather than via `ScanFragment`, so the only difference between the two inputs is the property under test.
- Adding non-test code? Do not - this module must remain test-only; production code goes in `MassIrisReplication`.

## See also

- `../MassIrisReplication` - the module under test; `FMassNetProfileBuilder`, `FMassNetReplicationExclusions`, and `UMassIrisReplicationSettings` are its surface.
- `Engine/Source/Developer/MassEntityTestSuite` - source of the shared `FTestFragment_*` fixtures and `MassEntityTestTypes.h`.
