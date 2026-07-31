---
name: 'MetasoundEngineTest'
purpose: 'Automation tests for the MetaSound plugin, including the sweep that validates every registered node class without per-node test code.'
status: 'production'
---

## Usage Notes

* Tests here need the `UObject` asset layer. That is the dividing line against the Epic-internal `AudioUnitTests` target, which covers the parts of `MetasoundGraphCore` and `MetasoundFrontend` that can be exercised with no asset at all. A case that does not need a `UMetaSound*` object, the audio device, or the editor should go there instead — it runs faster and in more configurations.
* Test paths use the `Audio.Metasound.<Area>.<Case>` hierarchy. Test *cases* are wrapped in `#if WITH_DEV_AUTOMATION_TESTS`; the shared fixtures and the module implementation are not, and they register data types at static init. Nothing here ships regardless — the module is `UncookedOnly` — but an unguarded fixture is live in every editor and commandlet run.
* New tests use `FMetaSoundFrontendDocumentBuilder` or `UMetaSoundSourceBuilder`. Existing tests built on the Frontend controller API are not a template — that API is being retired, and a test written against it is work that will need redoing.
* `FNodeTestGraphBuilder` (declared in `Public/NodeTestGraphBuilder.h`, this module's only public header) constructs a document, adds nodes, connects pins and builds an operator. It is itself still controller-based, so use it for graph shape but assert against the builder or the document, and do not copy its controller calls into new test bodies. `Metasound::EngineTest::GetAudioMixerDevice` and `GetSourceEnvironmentForTest` supply the mixer device and a Source-shaped environment.
* The automated node sweep is this module's broadest safety net and its most common source of unexpected farm failures. `Audio.Metasound.AutomatedNodeTest.{Bind,Reset,ValidOutputs}` walk the node class registry and, for each class, build a graph, create an operator, bind its vertices, reset it, and check its outputs are finite — no per-node test code required.
* The sweep is narrower than "every registered node". It covers native classes only, skipping `Template` classes, classes flagged `Deprecated`, asset-defined classes, and the auto-generated Input/Output/Literal nodes of **abstract** polymorphic data types. Deprecating a class is the only supported way to remove one from the sweep. The abstract-polymorphic skip is the sole behavioural carve-out, and it keys off the registry's `bIsPolymorphic` / `bIsAbstract` flags, never a class name.
* **Do not add carveouts to make the sweep pass.** Skip-on-node-type, null-operator-becomes-a-warning, and no-op-operator heuristics have each been proposed, landed and reverted. A node that cannot build an operator standalone is expected to fail here; the fix belongs in the node.
* It also proves less than it appears: `ValidOutputs` checks finiteness for **default** inputs only. Degenerate-input guards — triggers at frame 0 or at block size, coincident triggers, zero-length segments, negative or overflowing derived indices — are the node author's job and are not covered by any sweep.
* Register test-only nodes and data types inside a case's setup/teardown, not at module scope. A fixture registered at static init is enrolled in the farm-wide sweep and breaks it for everyone.

## Testing

This module *is* the tests, but it is not self-verifying: a case that silently stops asserting still passes. When fixing a bug, add the failing case first and confirm it fails against the unfixed code. Editor UI cases go through AutomationDriver and only build under `Target.bBuildEditor`, so a green non-editor run does not mean they ran.

## Dependencies

`UncookedOnly`, so nothing here ships. Editor-only dependencies (`MetasoundEditor`, `PropertyEditor`, `UnrealEd`) are conditional on `Target.bBuildEditor` and must stay that way — the non-editor test set has to keep building. This module may depend on anything in the plugin; nothing in the plugin may depend on it.

## Adding new code

* Does the case need a `UObject`, the audio device, or the editor? Here. Otherwise `AudioUnitTests`.
* Is it a reusable fixture — a test node, a test interface, a shared graph shape? Give it its own file pair here (see the poly test node and test interfaces) so unit and UI cases share one definition rather than each declaring a near-duplicate.
* Is it a node whose only purpose is to be tested? It belongs here, not in `MetasoundStandardNodes` — a test node registered in a shipping module is swept and shipped.
* Adding an editor UI case? AutomationDriver, under the `bBuildEditor` block, and prefer asserting against the document rather than against widget state where the invariant allows. When adding a graph output, `AddOutput`'s `bIsAudioOutput` decides whether an `FAudioBuffer` counts as a rendered channel — get it wrong and the generator's channel count disagrees with the graph.
* Tempted to relax an existing assertion to get green? See the sweep rules above.

## See also

* `../MetasoundEngine/README.md` — the asset types and subsystems most cases here drive.
* `../MetasoundFrontend/README.md` — the builder API new tests should be written against.
* `../MetasoundStandardNodes/README.md` — every registration there is subject to the sweep described above.
