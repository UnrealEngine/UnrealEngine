---
name: 'TargetingSystem'
purpose: 'Data-driven targeting framework that resolves a request into a set of target actors by running an ordered set of selection, filter and sort tasks'
status: 'experimental'
status_remark: 'ships disabled by default; the plugin folder sits under Experimental/ while the .uplugin declares IsBetaVersion'
---

## Purpose

A targeting request is identified by an `FTargetingRequestHandle`, and all of its state lives in
handle-keyed data stores rather than on any object the caller holds. Three surfaces initiate a
request: the subsystem directly from C++, `UAsyncAction_PerformTargeting` from any Blueprint, and
`UAbilityTask_PerformTargeting` from inside a gameplay ability. They differ only in how completion is
delivered; the request model underneath is the same.

## Status

There is no in-tree automated coverage, so projects adopting this plugin are effectively its
validation. The handle and data-store contracts described below are the parts most worth
understanding before depending on it.

## Usage Notes

- Handles are never released implicitly. `bReleaseOnCompletion` defaults to false on both `FTargetingAsyncTaskData` and `FTargetingImmediateTaskData`, so a caller must either set that flag or release the handle itself. Every data store keyed by an unreleased handle keeps its entry for the lifetime of the process.
- The data stores are process-global singletons reached through static accessors, not per-world or per-subsystem state, even though the entry point is a `UGameInstanceSubsystem`. Entries are shared across worlds in the same process, and releasing the handle is the only thing that clears them.
- Never replicate an `FTargetingRequestHandle`. It is an index into those process-local stores and carries no meaning on another machine; `NetSerialize` is overridden specifically to stop it going over the wire.
- Immediate requests run every task to completion without going latent. Async requests may stop between tasks and resume on a later frame. Choose by whether the caller can tolerate a frame boundary, not by how much work the tasks do.
- `MakeTargetRequestHandle` populates the mandatory data stores from a `UTargetingPreset`. `CreateTargetRequestHandle` does not, and leaves the caller responsible for setting up `FTargetingRequestData`, `FTargetingTaskSet` and `FTargetingSourceContext` before the request will run.

## Testing

- There are no tests in this module and nothing registered with the automation harness.
- Nothing is deliberately excluded; there is simply no coverage. Changes to task ordering, handle release, or the async state machine have to be validated in a project that consumes the plugin.

## Dependencies

- `TargetingSystem.Build.cs` is canonical. This section is policy only.
- `GameplayAbilities` is a public dependency, so every consumer inherits the ability system whether or not it uses targeting through one. Only `UAbilityTask_PerformTargeting` requires it, and the plugin cannot currently be taken as a non-GAS dependency.
- Debug-only storage and drawing are gated on `ENABLE_DRAW_DEBUG`. New debug affordances belong behind that gate rather than `WITH_EDITOR`, matching the existing debug data store.

## Adding new code

- Needed outside the module? `Public/`. Otherwise `Private/`. There is no `Internal/` here.
- Adding a task? `UTargetingTask` is `Const` and its instances are inline objects shared by every request that uses the owning preset. Per-request state must go in a handle-keyed data store, never on the task.
- Adding a data store? Put `DECLARE_TARGETING_DATA_STORE` in a header and `DEFINE_TARGETING_DATA_STORE` in a source file. The macro creates its own global and registers for handle release, so a project-specific store can live in a game module and does not need to be added here.
- Extending behaviour from Blueprint? Derive the `USimpleTargeting*` variants; the non-Simple bases are the native extension point.

## Deviations

- The module is named `TargetingSystem` while the plugin folder and its `Source/` subfolder are both named `GameplayTargetingSystem`. Reason: historical. The module name is authoritative; the directory names are not, and code should not infer one from the other.
- `UTargetingTask` is declared `Const`. Reason: task objects are shared configuration on a preset asset rather than per-request objects, and `Const` makes that visible to the compiler instead of only to reviewers.
- Targeting state lives in process-global data stores rather than on the subsystem. Reason: handle creation and data store access are both static, so stores cannot hang off a subsystem instance.

## Performance Expectations

- Each data store is a `TSortedMap` keyed by handle, so lookup cost and memory scale with the number of live unreleased handles rather than with the number of requests actually in flight. Releasing handles promptly is a performance requirement, not just hygiene.

## See also

- `../../../../Runtime/GameplayAbilities/Source/GameplayAbilities` - owns `UAbilityTask`, which `UAbilityTask_PerformTargeting` derives from, and applies the same shared-configuration rule to its gameplay effect components.
- `../../../../../Source/Runtime/GameplayTasks` - defines the task lifetime and ownership model that the ability task path inherits.
