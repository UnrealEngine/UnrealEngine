---
name: 'MetasoundStandardNodes'
purpose: 'The shipped library of general-purpose MetaSound nodes — oscillators, filters, envelopes, triggers, math, conversion — and the audio format types they operate on.'
status: 'production'
---

## Usage Notes

* This is the default home for a new general-purpose built-in node. A node belongs elsewhere only when it needs something this module cannot see: `MetasoundEngine` for assets, `UObject`s, `UWorld` or the audio device; `MetasoundFrontend` for the per-data-type template nodes that data type registration generates. **Title-specific nodes belong in the owning game plugin**, never here.
* Nodes register individually via `METASOUND_REGISTER_NODE` (or `METASOUND_REGISTER_NODE_AND_CONFIGURATION` when the node carries a configuration). The module-level `METASOUND_REGISTER_ITEMS_IN_MODULE` / `METASOUND_UNREGISTER_ITEMS_IN_MODULE` pair appears exactly once each, in `StartupModule` / `ShutdownModule`, and runs the list built at static init. That list is keyed by the `METASOUND_PLUGIN` and `METASOUND_MODULE` private defines and requires `METASOUND_IMPLEMENT_MODULE_REGISTRATION_LIST` once at file scope in one `.cpp`. Without the defines, registrations land on a shared global list and `METASOUND_UNREGISTER_ITEMS_IN_MODULE` compiles to nothing — the module then leaks its registrations on unload rather than failing loudly.
* **Registering a node enrolls it in the automated node sweep.** `Audio.Metasound.AutomatedNodeTest.*` builds, binds, resets and output-validates an operator for every swept class, with no per-node test code. A node whose operator cannot be constructed standalone — because it depends on being inside a Source, say — fails on the farm. Design for standalone construction; deprecation is the only supported way out.
* Editing a shipped node's default value in place silently re-voices existing content, and renaming a registered class breaks existing assets. Both are document-versioning problems rather than node-library ones — see `MetasoundFrontend`'s README for the class-versioning rules and the update-transform mechanism before changing either.
* Prefer node configuration over template instantiation, to minimize the duplicate code a template family compiles into the binary. Binary size is the constraint worth optimizing here; a small CPU cost at operator-creation time is a good trade for it. For a family that varies only by data type, `TVariantNodeFacade` from `MetasoundGraphCore` gives one registered node resolving its type at creation time instead of one registration per type — though it is still partly template-backed, so it reduces the duplication rather than eliminating it.

## Testing

* No tests in this tree, but the sweep is a floor, not coverage: it proves only that an operator builds, binds, resets and produces finite output *from default inputs*. Node behaviour testable without a `UObject` goes in the Epic-internal `AudioUnitTests` target, which already holds per-node cases for this module. Only cases needing an asset, the audio device or the editor go in `MetasoundEngineTest` as `Audio.Metasound.*`.
* DSP correctness for the underlying algorithms belongs with `SignalProcessing`, which owns the primitives most nodes here wrap. This module is mostly the node-shaped envelope around them.

## Dependencies

* No `Engine`, no `AudioMixer`, no editor modules. A node needing any of those belongs in `MetasoundEngine`, which is where the plugin's `Engine` and `AudioMixer` surface already lives — move the node up, never the dependency down.
* `CoreUObject` is deliberately *private*. The node library's public surface stays free of UObject coupling; promoting it lets asset and reflection concepts leak into headers that runtime code includes.
* `MetasoundGraphCore` is private and `MetasoundFrontend` is public, matching where the surface actually lies: registration types are public API, the operator machinery is an implementation detail.

## Adding new code

* Adding a node? Public header only if another module instantiates the node type directly. Most nodes need no public header and belong entirely in `Private/`.
* Does the node need an asset, a `UObject`, or the audio device? `MetasoundEngine`. Is it title content? The game plugin.
* Introducing a new data type? A type consumed only by this module's nodes may live here — the audio format types already do. A type the operator machinery or another node library needs goes in `MetasoundGraphCore`. Either way, registering it auto-generates Input/Output/Literal conversion nodes that are themselves swept, which an abstract type cannot satisfy.
* Adding a graph-facing enum? Use the enum registration machinery from `MetasoundFrontend`; hand-rolled enum-to-literal conversion will not surface correctly in the editor.
* Prototyping something unproven? Build it in the separate `MetasoundExperimental` plugin first — it is off by default and flagged experimental — then migrate it down into this module once it proves out. Core must never take a dependency pointing out at experimental.

## Deviations

* `NumIncludedBytesPerUnityCPPOverride = 120 * 1024` in `MetasoundStandardNodes.Build.cs`. Reason: the library is many small, heavily templated translation units, and the default unity size produces compilation units that are slow to build and memory-hungry.

## See also

* `../MetasoundFrontend/README.md` — registration macros, the data type registry, and the document model that references these node classes by key.
* `../MetasoundGraphCore/README.md` — `INode` / `IOperator`, `TVariantNodeFacade`, and the per-block execution contract every node here must satisfy.
* `../MetasoundEngineTest/README.md` — the automated node sweep that every registration here is subject to.
* `../../../../../Source/Runtime/SignalProcessing/` — owns the DSP primitives most nodes here wrap.
