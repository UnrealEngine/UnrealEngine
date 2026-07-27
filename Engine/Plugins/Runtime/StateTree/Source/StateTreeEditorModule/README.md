---
name: 'StateTreeEditorModule'
purpose: 'Compiler, editor representation, Blueprint K2 nodes, and editor UI for StateTree assets.'
status: 'production'
---

## Usage Notes

- `FStateTreeCompiler` converts `UStateTreeEditorData` into the compact runtime format baked into `UStateTree`. Compilation is split into two phases: `CompilePublic` (schema and binding surface — fast, affects dependent assets) and `CompileInternal` (full node bake). Prefer `UE::StateTree::Compiler::FCompilerManager::CompileSynchronously` or `QueueForCompilation`; do not call `FStateTreeCompiler` directly unless writing tooling.
- `UStateTreeEditingSubsystem` is the API surface for programmatic asset manipulation (adding states, nodes, setting data). After any K2_ modification call `MarkAsModified` to flag the internal step dirty, or `MarkAsPubliclyModified` if the schema or binding surface changed. Always follow with `RequestUIRefresh` if an editor window is open.
- `UStateTreeEditorData` is the edit-time owner of all states, nodes, evaluators, global tasks, and property bindings. It lives `Within=UStateTree` and is not present in cooked builds. Do not access it at runtime.
- `FStateTreeEditorNode` holds three separate data slots: the node template (shared/const struct, determines the node type), instance data (per-running-instance), and execution runtime data (persistent per-execution). Only the instance and execution runtime slots should be written via `K2_SetNodeInstanceData` / `K2_SetNodeExecutionRuntimeData`; writing to the template changes the node type for all instances.
- Node compile-time validation belongs on the node struct itself (override `Compile(ICompileNodeContext&)` in `StateTreeModule`, gated with `#if WITH_EDITOR`). This module invokes that override during compilation — do not duplicate validation logic here.
- `UStateTreeEditorDataExtension` attaches custom data and validation to a StateTree asset without modifying the core module. Override `Validate()` for schema-fixup logic that runs after every editor operation, and `HandlePostInternalCompile()` to post-process the compiled `UStateTree`.
- `UStateTreeEditorSchema` customizes editing rules (parameter bag schema class, transition editing rules). It is distinct from the runtime `UStateTreeSchema`, which controls which node types are permitted in the asset.

## Testing

Editor-driven tests live in `EngineTest/Plugins/AITests/Source/AITests/Private/StateTree/`. LLT/Catch2 tests that require the compiler (e.g. compile-and-run scenarios) are in `Source/StateTreeTestSuite/`.

## Adding new code

- Compiler logic → private methods on `FStateTreeCompiler` or `UStateTreeEditorDataExtension::HandlePostInternalCompile`.
- Schema or extension hooks → subclass `UStateTreeEditorSchema` or `UStateTreeEditorDataExtension` in the consuming module, not here.
- UI, detail customizations, asset factories → `Private/`, never expose to consuming modules unless required.
- New public API only if a consuming editor module needs it at compile time.

## Deviations

- `bAllowUETypesInNamespaces = true`. Reason: several node and compiler types are declared inside UE namespaces.
- `WITH_STATETREE_TRACE_DEBUGGER` is redefined independently in this module (non-shipping desktop configurations and shipping editor). Consumers of this module should use this module's definition rather than the runtime module's.
- This is a runtime-capable editor module: it depends on `UnrealEd`, `BlueprintGraph`, and other editor modules as public dependencies so that K2 nodes compile into the same binary used in standalone mode.
- Intentionally ships with the runtime module to support standalone (-game) targets. Splitting into a dedicated editor module is a known deferred task.

## See also

- `Source/StateTreeModule` — runtime execution engine; node base types (`FStateTreeTaskBase`, `FStateTreeConditionBase`), `FStateTreeExecutionContext`.
- `Source/StateTreeDeveloper` — developer utilities shared between this module and the runtime module.
- `Source/StateTreeTestSuite` — test harness and reusable test node types.
- `Engine/Plugins/Runtime/PropertyBindingUtils` and `PropertyBindingUtilsEditor` — property binding evaluation and editor support used by the compiler and editor UI.
