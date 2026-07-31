---
name: 'MetasoundEditor'
purpose: 'The MetaSound asset editor: graph UI, node and pin customizations, asset actions, factories, and the editor subsystem mediating between the Slate graph and the Frontend document.'
status: 'production'
status_remark: 'migrating off the Frontend Controller/Handle API to FMetaSoundFrontendDocumentBuilder'
---

## Status

Editor code is migrating off the Frontend Controller/Handle API onto `FMetaSoundFrontendDocumentBuilder`; the deprecation itself is described in `MetasoundFrontend`'s README. What matters here is *why* a controller handle is the wrong tool in the editor: a handle resolves against the document once and does not participate in the document modify delegates, so editor state built on one silently desynchronizes from the graph it is drawing. Connection validation, action-menu traversal, variable cycle checks, graph schema and node version replacement have already moved. Use the builder even where a handle still compiles.

## Usage Notes

* The editor graph (`UMetasoundEditorGraph`) is a view, not the source of truth — `FMetasoundFrontendDocument` is authoritative and the Slate graph is regenerated from it. It has not always been that way: the editor graph *was* the source of truth for some state, and document versioning is what carries that data forward onto the document, which is why old assets still arrive with editor-graph state to migrate. Treat any remaining editor-owned state as a migration target, not a place to add to. An edit must go through the builder and let the document modify delegates drive the refresh; mutating the `UEdGraph` and reconciling backwards is how the two representations diverge.
* Graph members are identified by ID, not by name, for the same reason as in the Frontend: a rename must not orphan the data hanging off a member — paged input defaults, member metadata, widget type choices. Editor code that keys off display names loses that data on rename.
* This module is `UncookedOnly`, not `EditorNoCommandlet`, so it loads in commandlets — cook, localization gather, resave. Startup and registration code here must tolerate running with no editor UI, no selection and no user; a commandlet force-loads plugins in an order no interactive session produces.
* The two preview stats are different kinds of number and must not be presented as one. "Relative Render Cost" is a *declared estimate* from `FGraphRenderCost` — the same figure the voice limiter consumes. The CPU readout is a *measurement* from the generator's render timing, which is editor-only (`ENABLE_METASOUND_GENERATOR_RENDER_TIMING`).
* Editor-side validation runs against the document, not the `UEdGraph`, and its results are pushed onto the view during synchronization. Add a new rule to the validation pass rather than to a node widget, or it will not survive the next reconstruction.
* `UMetaSoundEditorBuilderListener` exposes builder document changes to Blueprint via dynamic multicast delegates. It is the supported hook for editor scripting reacting to document edits; do not bind to the internal modify delegates from script-facing code.
* Graph analyzers drive the live values on connections during preview (see the connection manager). They are editor-preview instrumentation attached to a running generator, not part of the document, so nothing they surface should be persisted.
* Graph reconstruction can happen between a Slate handler being bound and being called. Capture weak references to widgets and re-resolve pin and builder pointers on every invocation — a raw capture taken mid-edit can outlive the node it belonged to.
* Concrete use of Kismet types is legitimate here because this module links `Kismet` directly, but the shared `SGraphPin` surface it builds on is being decoupled from Blueprint specifics engine-wide. Prefer schema virtuals and the registered factory/provider seams over reaching for `EdGraphSchema_K2` or Blueprint editor utilities.

## Testing

Editor tests live in `MetasoundEngineTest`, which pulls in `MetasoundEditor`, `PropertyEditor` and `UnrealEd` under `Target.bBuildEditor` and drives the UI through AutomationDriver. Add editor UI cases there rather than creating a test module here. Graph-editing behavior expressible without UI should instead be tested against the builder directly — it is faster, less brittle, and covers the path that actually holds the invariant.

## Dependencies

`UnrealEd`, `Slate`, `GraphEditor`, `PropertyEditor` and the rest of the editor surface are public here because this module *is* the editor boundary. They must not appear in any other MetaSound module, including under a build-configuration guard — the narrow exception being the editor-only document data in `MetasoundFrontend`, which needs `SlateCore` for one back-compat conversion. Anything that must run in a cooked game does not belong in this module.

## Adding new code

* Is it data that must persist in the asset? It belongs in `MetasoundFrontend` behind `WITH_EDITORONLY_DATA`, not here. Only presentation and interaction live in this module.
* Is it a graph mutation? Route it through `FMetaSoundFrontendDocumentBuilder` and let the modify delegates drive `Editor::FGraphBuilder::SynchronizeGraph`, which is the one path that reconciles the `UEdGraph` with the document (and its `SynchronizeNodes` / `SynchronizeConnections` / `SynchronizePinLiteral` helpers). Never edit the `UEdGraph` and reconcile afterwards, and do not hand-roll a partial sync alongside it.
* Is it a node visual, pin widget, or detail customization? Here, in the corresponding customization. Node *behavior* stays with the node in `MetasoundStandardNodes` or `MetasoundEngine`.
* Does it need to run at cook or in a commandlet? Re-read the `UncookedOnly` note above; if it genuinely must, it may not assume a window, a selection, or a user.
* Adding preview instrumentation? Say which kind of number it is. Mixing declared cost and measured time in one readout is the mistake this module is closest to making.

## See also

* `../MetasoundEngine/README.md` — owns the asset types this module edits and the builder subsystem it drives.
* `../MetasoundFrontend/README.md` — the document model, the builder API this module is migrating onto, and the editor-only document fields.
* `../MetasoundEngineTest/README.md` — where this module's AutomationDriver UI tests live.
