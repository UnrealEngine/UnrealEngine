---
name: 'MetasoundEngine'
purpose: 'The UObject and asset layer: UMetaSoundSource / UMetaSoundPatch, the Blueprint builder and cache subsystems, the asset manager, and the nodes that need Engine types.'
status: 'production'
status_remark: 'large deprecated surface; UObject registry superseded by IMetaSoundDocumentInterface'
---

## Status

This module carries the largest deprecated and experimental population in the plugin, spread across the asset classes, the subsystems and the registry rather than concentrated anywhere. Check the marker on a symbol before building on it; presence in `Public/` is not a stability signal here. Deprecated surface that no longer has callers is worth deleting rather than carrying, since it is also context an agent has to read past.

`MetasoundUObjectRegistry.h` is the clearest example of a surface that has been superseded without being removed: `IMetasoundUObjectRegistryEntry::NewObject` was deprecated in 5.3 and now `checkNoEntry()`s, asset creation having moved to the builder subsystem. What remains live is `UClass`-to-`FMetasoundAssetBase` casting and asset/transient-type classification; reach documents through `IMetaSoundDocumentInterface` instead.

## Usage Notes

* Builders are the supported way to create or modify a MetaSound from C++ or script. `UMetaSoundBuilderSubsystem` is the entry point and `FMetaSoundFrontendDocumentBuilder` is the layer beneath. Constructing asset objects and hand-editing the document does not fire the modify delegates the editor and the node-class registry depend on, so the asset and the registry drift apart.
* Apply document mutation from the game thread. Builders are not thread-safe, and the modify delegates they fire drive editor and registry work that assumes game-thread execution; there is no supported way to build off-thread.
* Only one builder may be active on a document at a time. `IMetaSoundDocumentInterface::IsActivelyBuilding` reports it and `OnBeginActiveBuilder` / `OnFinishActiveBuilder` bracket the lifetime; holding a builder across frames blocks all other mutation of that asset.
* `UMetaSoundSource::ResolveSourceFormatAndNumChannels` is the asset-side authority for output format and channel count, called by both `CreateSoundGenerator` and the operator cache subsystem. `MetasoundGenerator` derives the render-side count separately from `SourceFormatName`; the two must agree, so change them together and do not add a third derivation.
* Graph registration is asynchronous and holds a reference to the asset for the duration, so a game-feature MetaSound unmounted mid-registration is reported as a leaked package. Content teardown must go through the normal plugin unmount path — `MetasoundFrontend` hooks it and drains the pipe pre-GC — rather than dropping packages behind it.
* `UMetaSoundOutputSubsystem` is where gameplay reads values back out of a playing MetaSound. Route new gameplay-facing output access through it rather than growing the audio component surface.
* `UMetaSoundCacheSubsystem::PrecacheMetaSound` builds operators ahead of playback. The asset must not be structurally modified between precache and play, or the cached operator no longer matches the document.
* Asset tags are a public contract, not an implementation detail. Versioning state is published as a tag so folder-level actions can skip assets already up to date instead of loading everything; renaming or dropping a tag breaks that tooling and any content scripts keyed off it.
* A transient editor-graph pointer on an asset must be `UPROPERTY(Transient, NonTransactional)`. `Transient` alone still round-trips through the undo buffer, so undo restores a null graph on a property that callers assume is valid.
* Keep the two rate surfaces distinct. `UMetaSoundSettings::SampleRate` / `BlockRate` are authored `FPerPlatform` project settings and are the supported way to vary rate by platform. The CVar overrides that `MetasoundSource` also consults (`au.MetaSound.BlockRate`, `au.MetaSound.SampleRate`) are development-only and are slated for removal — do not build features on them, and do not ship content that depends on a non-default value, since a graph's behavior is authored against the operator settings it was built with.
* Channel-agnostic (CAT) types always register. CAT nodes are flagged Experimental, so the editor offers them only while `au.MetaSound.Editor.ShowExperimentalNodes` is set. The MetaSound Experimental plugin sets it at project-setting priority when its editor module loads, so an ini or the console can still turn it off. Graphs that already use them load and play either way.

## Testing

Tests for this module — and for `MetasoundFrontend`'s asset-dependent paths — live in the sibling `MetasoundEngineTest` module as `Audio.Metasound.*` cases. Put new asset-level, builder-level and interface-versioning tests there; do not add a test module here. Cases needing no `UObject` belong further down, in the Epic-internal `AudioUnitTests` target.

## Dependencies

* This is the only runtime module in the plugin permitted a public `Engine` dependency, and that is the load-bearing reason it exists. Code needing `Engine`, `UWorld`, a `UObject` asset or the `FAudioDevice` moves *up* to this module; the dependency never moves down into `MetasoundFrontend` or `MetasoundGraphCore`, which must stay usable from cook, commandlets and tools.
* `MetasoundGenerator` and `MetasoundGraphCore` are private. Keep them private — consumers of this module should be reaching for asset and subsystem APIs, not the execution layer.
* `AssetRegistry` is private and used for asset discovery and tag queries; see the asset-tag note above for why that surface is more public than the dependency suggests.
* `AudioChannelAgnosticCore` is an external engine module, not part of this plugin, despite the naming symmetry.

## Adding new code

* Adding a node? Only if it needs `Engine`, a `UObject`, or the audio device. Otherwise `MetasoundStandardNodes`; if it is title content, the owning game plugin.
* Adding a MetaSound asset type? Implement `IMetaSoundDocumentInterface`, pair it with a builder UClass through `GetBuilderUClass`, and register it with the UObject registry. Do not add document accessors to the new class — the interface *is* the accessor.
* Adding a Blueprint-callable API? It goes on a subsystem (`UMetaSoundBuilderSubsystem`, `UMetaSoundOutputSubsystem`, `UMetaSoundCacheSubsystem`), not on the asset UClasses. Asset classes stay data-shaped.
* Adding editor behavior — factories, customizations, graph UI, asset actions? `MetasoundEditor`, never here. Editor-only *document data* is the exception and belongs in `MetasoundFrontend` behind `WITH_EDITORONLY_DATA`.
* Prototyping? Build it in the `MetasoundExperimental` plugin, then migrate down into this module. Nothing here may depend on experimental.

## See also

* `../MetasoundFrontend/README.md` — declares `IMetaSoundDocumentInterface` and owns the document model these assets serialize.
* `../MetasoundGenerator/README.md` — executes the graphs these assets produce and consumes the format resolution above.
* `../MetasoundEditor/README.md` — the editor module for these asset types.
* `../MetasoundEngineTest/README.md` — where this module's tests live.
