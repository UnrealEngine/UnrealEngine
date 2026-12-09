---
name: 'MetasoundFrontend'
purpose: 'The serialized MetaSound document model, the builder API that mutates it, and the registries that resolve node classes, data types and interfaces by key.'
status: 'production'
status_remark: 'Controller/Handle API being retired in favor of FMetaSoundFrontendDocumentBuilder'
---

## Purpose

Three public surfaces that are easy to conflate:

* The **document model and builder**. `FMetasoundFrontendDocument` is the serialized form of a MetaSound; `FMetaSoundFrontendDocumentBuilder` is the supported way to mutate it. Asset UClasses expose their document by implementing `IMetaSoundDocumentInterface`, which is declared here and implemented in `MetasoundEngine`.
* The **registries**. Node classes, data types, interfaces, node templates and vertex analyzers register at module startup and are resolved by key when a graph is built.
* The **update and versioning transforms**. `FAutoUpdateRootGraph`, `FUpdateRootGraphInterface` and `FVersioningManager` migrate documents that were authored against older node classes, interfaces and document formats. When each of these runs is not evident from their call sites — see Usage Notes.

## Status

The `IDocumentController` / `I*Controller` handle API in `MetasoundFrontendController.h` is being retired; `FMetaSoundFrontendDocumentBuilder` is the destination for everything the controllers offered, and editor code has largely migrated. Do not add controller entry points. A fix applied to a controller path must be applied to the equivalent builder path too — the two have drifted and been fixed independently more than once.

The transform hierarchy is moving with it: `IGraphTransform` and `INodeTransform` are deprecated as of 5.8 in favor of `IBuilderTransform` / `IBuilderVersionTransform`, which operate on a builder rather than on a controller handle.

Two other surfaces here are slated for removal rather than replacement: the graph-level Send/Receive nodes, and the CVar block-rate / sample-rate override surface (`au.MetaSound.BlockRate`, `au.MetaSound.SampleRate`, with the `Get*Override` accessors and change delegates declared alongside `FMetasoundAssetBase`). Do not build on either.

## Usage Notes

* Document entities are identified by `FGuid`, never by name. Nodes, members and pages are keyed by ID so a rename does not orphan the data hanging off them (paged input defaults, member metadata, editor widget options). Matching a node or vertex by `(Name, TypeName)` is a bug: match on the ID and let the existing viability check (`IsValidEdge` / `CanConnectTo`, both castability-aware) decide whether a connection survives.
* Be deliberate about which `FText` a document serializes. Display names and descriptions declared in C++ must have a single source of truth, the C++ declaration, so don't save them into documents: a saved copy causes localization collisions when the C++ text changes. Keep that text transient (`SetSerializeText(false)`) and restore it from the registry after load. Serialize `FText` only when a user authored it, such as graph input and output names.
* Generate member names through `FMetaSoundFrontendDocumentBuilder::GenerateUniqueMemberName` rather than composing them. `Frontend::GetInvalidMemberNameCharacters()` is the authority on legal characters, and shipped assets contain names that would not validate today, so name-based lookups must tolerate them.
* Do not retain registry entries. Direct access to `IInterfaceRegistryEntry` and to node-class registry internals is deprecated in 5.7/5.8 in favor of taking a copy (`FindInterface`) or querying `Metasound::Frontend::ISearchEngine`. Registries are mutated by asynchronous registration, so a raw entry pointer is not safe to outlive the call that produced it.
* Asynchronous node-class registration keeps UObjects alive. `INodeClassRegistry` builds graphs on a `UE::Tasks` pipe and holds a `TScriptInterface<IMetaSoundDocumentInterface>` for the duration, so content torn down mid-flight is reported as a leaked package. The registry self-heals by hooking `IPluginManager::OnPluginUnmounted` at module startup and by draining the pipe pre-GC (`au.MetaSound.WaitForAsyncRegistrationOnGC`, default on, re-checked per GC so it can be disabled live if the wait causes hitches). Teardown must therefore go through the normal plugin unmount path rather than dropping packages behind it; there is no public entry point to force the drain.
* `FMetasoundAssetBase` is misnamed and its own class comment says so, which obscures a split worth knowing. Its live purpose is the graph registration lifecycle and `FMetasoundAssetProxy` creation. Reference-graph queries are runtime while their mutators are `WITH_EDITOR` and cook registration is `WITH_EDITORONLY_DATA`, so the same responsibility appears and disappears with build configuration. Everything document- or editor-graph-shaped on it is being retired in favour of `IMetaSoundDocumentInterface` — do not extend the class.
* Auto-update is editor-only *today*, and for performance reasons rather than correctness ones: `FAutoUpdateRootGraph` sits entirely inside `WITH_EDITORONLY_DATA`, so nothing re-points node classes in a cooked build and a class version bump landing after cook is not picked up. Do not treat that as permanent — it could run in cooked if the cost were acceptable, so keep transforms cheap and safe to run there. Within editor builds it is also *not* confined to the cook path: it runs from `UpdateAndRegisterForExecution` whenever `FMetaSoundAssetRegistrationOptions::bAutoUpdate` is left at its default `true`, which the asset-subsystem and preset-template re-registration paths do. `UMetaSoundSettings::bAutoUpdateEnabled` and both auto-update deny-lists are deprecated and inert.
* Auto-update can drop connections and only warns about it. A minor version bump re-resolves in place; a major version bump needs a registered `INodeUpdateTransform` (still `UE_EXPERIMENTAL`) and otherwise loses the node's edges. `UMetaSoundSettings::bAutoUpdateLogWarningOnDroppedConnection` is the only signal, so a bad transform presents as missing audio rather than as an error.
* Node class versioning lives here because it is a document concern, not a node-library one, and it applies to natively-registered classes only — asset-defined node classes are versioned as assets instead. A class is identified in serialized documents by `FNodeClassName` plus `MajorVersion`; versioning means keeping the name and raising `MajorVersion`, and the display name is not interchangeable with the class name. Renaming a registered class breaks existing assets unless a migration is registered.
* Know which updates apply themselves before choosing a version bump. Minor-version updates are applied automatically. Interface updates can occur without a minor bump at all. Major-version updates are applied only when a registered `INodeUpdateTransform` says so via `ShouldAutoApply()` — otherwise existing content keeps the old class until someone updates it by hand.
* Changing a shipped node's default value is the narrow case that needs a transform. The problem is not the edit itself but preserving content that never overrode the default: `FMaintainDefaultsNodeUpdateTransform` moves such nodes onto the new class while leaving already-overridden values untouched. Register it through `INodeClassRegistry::RegisterCustomNodeUpdateTransform` in the owning module's `StartupModule` under `WITH_EDITORONLY_DATA`, keyed on the *old* class name and *old* major version.
* `FTrigger` lives here rather than in `MetasoundGraphCore`, which surprises people. A trigger carries a frame index within the block, so any node consuming one must handle index 0, index equal to block size, multiple coincident triggers and zero-length segments, and must clamp derived indices — never assume a trigger lands at the start of a block. The automated node sweep exercises default inputs only and will not catch any of it.
* Document versioning is asynchronous and distinct from auto-update. `FVersioningManager::VersionAssetAsync` migrates the document *format* on load; call `WaitUntilVersioningComplete` before reading a freshly loaded document. Interface versioning goes through `VersionInterfaces` and the transform the interface registry returns from `GetUpdateTransform`, which is a shared pointer specifically so the accessor can be thread-safe.
* `UE_METASOUND_DISABLE_5_6_NODE_REGISTRATION_DEPRECATION_WARNINGS` is a public define, default `0`. Setting it to `1` mutes the deprecation warnings for nodes still on the pre-5.6 constructor signature. It changes no behavior.
* Do not use the graph-level Send and Receive nodes, and do not add new ones. `TSendNode` is already `UE_DEPRECATED(5.8, "This will no longer be supported")` and the Receive side is going the same way. Addressable node-to-node messaging is not a supported way to build a graph — connect vertices, or drive the graph from the parameter path.
* Pages are the sanctioned way to scale a MetaSound's cost across platforms *without changing its interface* — a cheaper graph or cheaper input defaults for a constrained target, behind the same inputs and outputs. Reach for them before reworking a source's interface to solve a source-level performance problem. Two things catch people out: input defaults and graphs page **independently**, so a page existing for one says nothing about the other; and resolution falls back to an available page when nothing matches the target, so a missing page degrades quietly rather than failing. Pages resolve at cook and in the editor, and unused ones are stripped at cook.
* Document templates and node templates are different systems with confusingly similar names. A *document* template shapes a whole document — presets are one (`FMetaSoundFrontendPresetTemplate`). A *node* template generates a node's interface on the fly through `INodeTemplate`, which is how reroute and input nodes work. Adding to one does not get you the other.
* `UpdateAndRegisterForExecution` and `UpdateAndRegisterForSerialization` are not interchangeable. The execution flavor is the runtime registration path; the serialization flavor is the cook/save path, and it is where ID determinism and auto-update run. Calling the wrong one produces content that registers but was never brought up to date, or cook work on a path that should have been cheap.
* Runtime parameter traffic nonetheless does not travel along graph edges: `FDataTransmissionCenter` underneath is how parameters reach a playing MetaSound. Senders and receivers are meant to have long lifecycles — acquiring one is expensive enough that per-tick acquisition is a mistake — and an individual `TSender` / `TReceiver` is single-thread even though the transmission system as a whole is thread-safe. Note also that most non-audio types cannot be mixed, so two senders to one address means one of them silently wins.

## Testing

* This module has no tests in its own tree. They live in two places, split by whether the case needs a `UObject`:
  * `AudioUnitTests` (Epic-internal, Catch2 under the LowLevelTests harness) covers what can be exercised without an asset — data type registration, vertex interfaces and constructor vertices, node configuration, operator builder rebind, and frontend query / variable / subgraph behavior. `MockAssetManager` and `MockMetaSoundObject` there stand in for the Engine layer.
  * `MetasoundEngineTest` (`UncookedOnly`, CQTest plus AutomationDriver) covers everything needing real `UMetaSound*` assets or the editor, including builder regression cases tagged `[MustPass]`.
* Connection maintenance, node interface update, and dependency replacement are three independent paths onto the same invariant. A fix or a test for one is not coverage for the other two — add a case per path, in whichever harness that path is reachable from.


## Dependencies

* Must not depend on `Engine`, `AudioMixer`, or any editor module. The document model sits below the audio engine's consumers — `MetasoundGenerator` is where `AudioMixer` enters the plugin — and must stay readable by cook, commandlets and tools that never link `Engine`.
* `Slate` and `SlateCore` are public dependencies only under `Target.bBuildWithEditorOnlyData`, and `Types/SlateVector2.h` is the only Slate include in the module. Do not widen this: a Slate vector type reaching the serialized document is what `FMetasoundCommentNodeIntVector` exists to undo.
* `Json` and `JsonUtilities` are public for historical reasons only — no public header exposes a Json type, and JSON is used only in `Private/`. They can be demoted to private; do not add a public Json surface on the assumption that one already exists.

## Adding new code

* Public or private? `UE_INTERNAL` on a `Public/` header marks a permanent plugin-internal boundary and carries no deprecation guarantee — such symbols may be deleted outright. If something is meant for outside consumers, put it on the ordinary public surface rather than marking it internal and promoting it later.
* Adding a node? Only if it is a per-data-type template that data type registration instantiates for *every* registered type — that is the property `TInputNode`, `TOutputNode`, `TLiteralNode`, `TAutoConverterNode` and the array nodes share, and it is why they live here rather than in a node library. (`TSendNode` / `TReceiveNode` have the same shape but are deprecated — do not model new work on them.) Such nodes are registered as a side effect of `RegisterDataType<T>()`, not by a per-node registration macro. A node hand-written against one concrete type belongs in `MetasoundStandardNodes`, or in `MetasoundEngine` if it needs assets.
* Adding a document mutation? It goes on `FMetaSoundFrontendDocumentBuilder`. If an equivalent controller entry point exists, deprecate it rather than maintaining both.
* Adding a path that mints IDs during cook, save or versioning? Wrap it in `FDocumentIDGenerator::FScopeDeterminism`, as the serialization and versioning paths already do. Outside a determinism scope, node and class IDs differ between cooks of identical source content, and the failure surfaces as a cook-determinism error far from the code that minted the ID.
* Adding a registry query? Extend `ISearchEngine` rather than exposing registry internals; queries that hand out entry pointers cannot be made thread-safe.
* Adding a UObject asset type that hosts a document? It implements `IMetaSoundDocumentInterface` and lives in `MetasoundEngine`. This module declares the interface and must not know the concrete classes.
* Editor-only document fields belong here behind `WITH_EDITORONLY_DATA`, not in `MetasoundEditor`. The document is a single serialized type; moving its editor fields to another module would break versioning.

## Deviations

* `bValidateExperimentalApi = false` in `MetasoundFrontend.Build.cs`. Reason: the module consumes engine APIs still marked experimental, and the check would fail the build on dependencies this module does not control.
* `NumIncludedBytesPerUnityCPPOverride = 294912` (288 KB), a *reduction* to ~75% of UBT's 384 KB default. Reason: measured with UBT's `ProfileUnitySizes` mode — the document and builder translation units are individually large, so smaller unity blobs parallelize better here. Re-measure rather than reasoning about it if the file set changes materially.
* `UE_METASOUND_DISABLE_5_6_NODE_REGISTRATION_DEPRECATION_WARNINGS` is a `PublicDefinitions` entry rather than a target setting. Reason: the pre-5.6 node constructor signature is still widely used downstream, and consumers need to mute the warning without editing engine build rules.

## See also

* `../MetasoundGraphCore/README.md` — the UObject-free node and operator runtime this module generates graphs for; `TPolymorphicTraits` lives there and governs which connections the builder may keep across a retype.
* `../MetasoundEngine/README.md` — owns `UMetaSoundSource` / `UMetaSoundPatch`, the `IMetaSoundDocumentInterface` implementations, and the Blueprint builder subsystem.
* `../MetasoundStandardNodes/README.md` — where general-purpose nodes belong.
* `../MetasoundEngineTest/README.md` — where this module's asset-dependent tests live, and the node sweep every registration is subject to.
* `../../../../../Source/Runtime/AudioExtensions/` — owns `IAudioProxyDataFactory` and the parameter-transmitter interfaces implemented here.
