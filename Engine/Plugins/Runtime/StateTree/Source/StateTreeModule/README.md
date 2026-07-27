---
name: 'StateTree'
purpose: 'Runtime execution engine for StateTree assets — a hierarchical, data-driven state machine framework for game logic.'
status: 'production'
---

## Usage Notes

- StateTree is a general-purpose framework used across many engine systems (UI, Audio, Mass, actor components). Node types and schemas must remain domain-agnostic; system-specific logic belongs in the consuming module's own nodes.
- `UStateTreeSchema` controls which node types are permitted in an asset. Constrain asset selection to a schema using `meta=(RequiredAssetDataTags="Schema=MySchemaClass")` on `UPROPERTY`.
- Users generate a StateTree asset in the editor, compile it, save it, and can then execute it.
- Use `FStateTreeExecutionContext` for running an asset. Callers start it with `Start()`, tick with `RunTick()`, and stop with `Stop()`.
- Use `FStateTreeWeakExecutionContext` for async task patterns (waiting on a latent action, delegate, or async callback): capture `FStateTreeWeakExecutionContext` via `Context.MakeWeakExecutionContext()` during tick and store it in the callback. The weak context becomes invalid once the owning state exits. Promote it to `FStateTreeStrongExecutionContext` to call `FinishTask`, `SendEvent`, `RequestTransition`, or for instance data access.
- Enter conditions are evaluated during state *selection*, before `EnterState` is called and before per-instance data is allocated. If any enter condition fails the state is skipped and selection continues; they cannot read instance data.
- Tasks control state lifetime by returning `EStateTreeRunStatus::Succeeded` or `Failed` from `EnterState` or `Tick`, which arms a completion transition. To imperatively request a transition from inside a task, override `TriggerTransitions()` and set `bShouldAffectTransitions = true` (default `false`).
- Transitions are evaluated each tick after all tasks tick, bottom-up across the active state stack. Buffered `RequestTransition` calls take priority first; then completion (`OnStateCompleted`/`OnStateSucceeded`/`OnStateFailed`), tick, event, and delegate triggers are evaluated in that order. When multiple transitions fire, the one with the highest `EStateTreeTransitionPriority` wins.
- Node structs are `const` and shared across all running instances. All mutable per-instance state must live in the node's `FInstanceDataType`. Never store mutable state on the struct itself.
- `SharedInstanceData` leaks memory — use `EvaluationScopeInstanceData` instead.
- External data (owner actor, components, subsystems) must be registered via `Link()` on each node and injected each tick through `FOnCollectStateTreeExternalData`. The tree will fail to start if any required external data is missing.

## Testing

- Tests live in `Source/StateTreeTestSuite/` and run under the LLT/Catch2 harness. They test the execution and the compiler.
- Additional editor-driven tests are in `EngineTest/Plugins/AITests/Source/AITests/Private/StateTree/`.
- The recorded trace is consumed by the StateTree Debugger, which integrates with the RewindDebugger and is available on desktop Editor/Program targets (`WITH_STATETREE_TRACE_DEBUGGER`).
- The visual logger can display the appropriate log for each instance.

## Adding new code

- This is the runtime module. Everything editor or compilation related should go in the appropriate module.
- New tasks should go where the schema is specified.
- Use the Internal/ if the file is only needed by StateTreeEditorModule. It prevents a file from becoming public just for the editor.

## Deviations

- `UnrealEd` and `BlueprintGraph` are public dependencies of this runtime module when `bBuildEditor`. Reason: the compiler and K2 nodes must ship in a single binary that works in standalone (`-game`) mode; splitting into a dedicated editor module is a known deferred task.

## Performance Expectations

- `FStateTreeExecutionContext::Tick` is called per-actor per-frame for AI agents. Enable `ScheduledTick` for ticking the AI agents only when needed.
- `FStateTreeExecutionContext` is not thread-safe. Some schemas (e.g. Mass) can run the execution of an instance on any thread. Schemas that accept Blueprint tasks need to run on the Game Thread.
- Property binding copy happens each tick before node execution.

## See also

- `Source/StateTreeEditorModule` — compiler (`FStateTreeCompiler`), editor state representation (`UStateTreeEditorData`), K2 nodes.
- `Source/StateTreeDeveloper` — developer utilities shared between the runtime and editor modules.
- `Source/StateTreeTestSuite` — test harness and reusable test node types consumed by StateTree tests elsewhere.
- `Engine/Plugins/Runtime/PropertyBindingUtils` — property binding evaluation used to resolve node input bindings at runtime.
- `Engine/Plugins/Runtime/GameplayStateTree` — actor component (`UStateTreeComponent`) that drives a StateTree asset on an actor.
- `SmartObjects` and `GameplayBehaviors` plugins that are designed to be used together with StateTree.