---
name: MassCrowdTestSuite
purpose: 'Automation tests for MassCrowd traits, built on the AITestSuite instant-test harness.'
status: experimental
status_remark: 'lives in the experimental MassCrowd plugin (IsExperimentalVersion=true, EnabledByDefault=false)'
---

## Purpose

Holds the automation tests for MassCrowd. A separate module so the tests can link `MassCrowd` and the MassGameplay modules it builds on without a test dependency in the runtime module. The module ships only an empty `IModuleInterface`; all content is test translation units in `Private/`.

## Usage Notes

- No consumer should take a dependency on this module.
- Tests register under `System.Mass.Crowd.*` via the `AITestSuite` `IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS` harness, editor context only.
- `System.Mass.Crowd.ServerRepresentationTrait.*` builds `UMassCrowdServerRepresentationTrait` the way `FMassEntityConfig::ValidateEntityTemplate` does (a `Validation` build per execution target through `BuildFromTraits`). The subsystem-free cases use a game world (`FTestWorldWrapper`) created with `mass.RuntimeSubsystemsEnabled` off and under `UMassEntitySubsystem::FScopedAllowCreationForWorld`: it has an entity manager but no `UMassCrowdRepresentationSubsystem`.

## Testing

Run from the Automation window or the command line with a project that enables MassCrowd, e.g. `-ExecCmds="Automation RunTests System.Mass.Crowd"`.
