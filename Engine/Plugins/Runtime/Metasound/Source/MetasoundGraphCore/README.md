---
name: 'MetasoundGraphCore'
purpose: 'Defines what a MetaSound node, graph and operator are, and executes them: the vertex/data-reference model, the operator builder, and the per-block execution contract.'
status: 'production'
status_remark: 'node constructor and class-interface migrations in progress; large experimental surface'
---

## Status

Two migrations are live in the type system:

* Registered nodes are expected to take `(FNodeData, TSharedRef<const FNodeClassMetadata>)`, introduced in 5.6. The old signature still compiles and still warns; the warning is mutable per consumer via `MetasoundFrontend`'s `UE_METASOUND_DISABLE_5_6_NODE_REGISTRATION_DEPRECATION_WARNINGS`, which defaults to `0` — not muted.
* `FNodeClassMetadata::DefaultInterface` is an `FClassInterface`, not an `FVertexInterface`. `FNode` and `FGraph` hold a separate mutable `FVertexInterface` for instance-level work, and `SetVertexInterface` / `IsVertexInterfaceSupported` are gone. Code that treats a class's declared interface and a node instance's interface as the same type is working against the model.

`TVariantNodeFacade` is the intended replacement for per-data-type node registration: one registered node that resolves its type at operator-creation time from the bound variant vertex, instead of N templated registrations. Prefer it for new node families.

Seven of the module's public headers carry `UE_EXPERIMENTAL` — the polymorphic data-type system, the data-reference and vertex-data surfaces, and parts of the node interface. Read that marker as "under active development", not "may be removed": these features are expected to be supported, and the marker exists so their APIs can shift without committing to a deprecation cycle while the feature work lands. Build on them, but expect to absorb signature churn rather than a deprecation shim.

The dynamic-graph runtime is *not* marked experimental, but it is largely private (`IDynamicOperatorTransform` is a private type, only forward-declared publicly), so it is not a stable extension point either.

## Usage Notes

* `TPolymorphicTraits` and the castability rules in `MetasoundPolymorphic.h` are the authority on whether two vertices may connect. Exact `TypeName` equality is *not* compatibility: a type-name comparison silently drops connections that are legitimately castable, and it fails open rather than erroring, so ask the castability check instead of comparing names.
* Runtime graph mutation belongs at this layer, not above it. `FDynamicOperatorTransactor` transforms an already-built operator — it acts on the executing graph, not on serialized data, which is why it sits below the document model.
* `FGraphRenderCost` is not internally synchronized — accumulate and read it on the audio render thread only. The cost a node reports is a *declared estimate*, not a measurement, and it feeds voice limiting, so a node that under-declares gets over-subscribed. `UE_METASOUNDRENDERCOST_TRACK_NODE_HIERARCHY` defaults to `!UE_BUILD_SHIPPING`, so the hierarchy behind a cost figure does not exist in shipping.
* `FOperatorSettings` (sample rate, block rate) is fixed for an operator's lifetime. Read it at construction; recomputing per block is both wasted work and a correctness trap if a node caches derived values.
* `Reset` is discovered by signature, not by `override`. `TIsResetMethodDeclared` matches exactly `void Reset(const IOperator::FResetParams&)`; any other spelling makes `GetResetFunction()` return `nullptr`, which is a legal "needs no reset" answer — so a typo'd reset silently never runs, with no compile error. Because operators are pooled and reused across voices, that presents as a wrong first block on a *later* play, not on the first.
* `FMetasoundEnvironment` is static per-instance context, in the sense an OS environment is — **not** a communication channel. Do not add fields to it to pass runtime or gameplay state between systems, and do not read it expecting live values; that is what the parameter path exists for. `GraphHierarchy` is the most dynamic thing in there and it is debug-only. Reference the exported `FLazyName` constants rather than string literals — the key strings are not a contract and have been corrected in place before.
* Vertex text declared in C++ (`FDataVertexMetadata` display name and description) is the single source of truth for that text. The frontend doesn't save it into documents, because a saved copy causes localization collisions when the C++ text changes, so text derived from it has to be computed again after load. See `../MetasoundFrontend/README.md`.
* `FProfilingOperator` and the `au.MetaSound.ProfileAllGraphs` node-filter cvars are always compiled in; only the declared-vs-measured reporting behind `au.Metasound.Profiling.RelativeRenderCost` is gated on `UE_METASOUND_DEBUG_ENABLED`.

## Testing

* No tests in this tree. Coverage lives in the Epic-internal `AudioUnitTests` target (Catch2 under the LowLevelTests harness), which is where the operator-builder rebind, variant node facade, vertex interface and interface-data, dynamic operator, and incremental sort cases live. This module is testable in isolation precisely because it has no asset or registry dependency — keep it that way.
* Behavior reachable only through a built graph is covered by `Audio.Metasound.*` automation in `MetasoundEngineTest`.

## Dependencies

Must not depend on `Engine`, `AudioMixer`, `MetasoundFrontend`, or any editor module. Every other module in the plugin sits on top of this one, so a dependency added here is added to the audio render path and to every tool that reads a MetaSound. `CoreUObject` is public for reflection-adjacent primitives only; no `UObject` may be dereferenced on the operator execution path.

## Adding new code

* A new node, graph or operator primitive, or a change to the execution model? Here — but this is the highest-blast-radius module in the plugin, so prefer extending an existing seam over adding one.
* A general-purpose DSP or control node? Not here. This module holds the machinery plus the few nodes the machinery itself needs (variables, variants). Shipped nodes go in `MetasoundStandardNodes`.
* Does it need documents, registries, or serialization? That is `MetasoundFrontend`; the dependency does not run in that direction.
* A new data type? It goes here only if the operator machinery itself needs it, or more than one node library does. A type consumed solely by one library's nodes may live with them — `MetasoundStandardNodes` owns its audio format types, for instance. Registration always resolves through `MetasoundFrontend`'s data type registry either way.
* A node family that varies only by data type? Use `TVariantNodeFacade` rather than a templated node registered once per type.
* Anything on the operator execution path? No heap allocation, no locks, no `UObject` access — see Performance Expectations.

## Performance Expectations

`IOperator::Execute` and everything it reaches run once per audio block on the audio render thread under a hard deadline. No allocation, no blocking, no `UObject` access. Hoist what can be hoisted into operator construction, which runs off the render thread. Per-block cost here multiplies by concurrent MetaSound voices, which is the budget the render-cost system exists to police.

## See also

* `../MetasoundFrontend/README.md` — the document model and registries that produce the `FGraph` instances built here.
* `../MetasoundGenerator/README.md` — drives `IOperator::Execute` from the audio mixer's `ISoundGenerator` callback.
* `../MetasoundStandardNodes/README.md` — the node library built on the interfaces defined here.
