// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

// Stable model-facing error codes shared across dialects. Existing spellings are public API.
namespace UE::GraphDsl::ErrorCodes
{
	// --- Asset, domain, and schema routing ---
	inline constexpr FLazyName AssetLoadFailed(TEXT("asset-load-failed"));
	inline constexpr FLazyName NoDomain(TEXT("no-domain"));
	inline constexpr FLazyName UnknownDomain(TEXT("unknown-domain"));
	inline constexpr FLazyName WrongAssetClass(TEXT("wrong-asset-class"));
	inline constexpr FLazyName UnsupportedAssetClass(TEXT("unsupported-asset-class"));
	inline constexpr FLazyName MacroLibraryUnsupported(TEXT("macro-library-unsupported"));
	inline constexpr FLazyName SchemaUnsupported(TEXT("schema-unsupported"));
	inline constexpr FLazyName WriteUnsupported(TEXT("write-unsupported"));

	// --- Scope addressing ---
	inline constexpr FLazyName MalformedScope(TEXT("malformed-scope"));
	inline constexpr FLazyName UnknownScopeSegment(TEXT("unknown-scope-segment"));
	inline constexpr FLazyName ScopeSegmentNotSubgraph(TEXT("scope-segment-not-subgraph"));
	inline constexpr FLazyName ScopeSegmentNoGraph(TEXT("scope-segment-no-graph"));

	// --- Sessions and staged edits ---
	inline constexpr FLazyName NoReadSession(TEXT("no-read-session"));
	inline constexpr FLazyName StaleRevision(TEXT("stale-revision"));
	inline constexpr FLazyName RevisionMismatch(TEXT("revision-mismatch"));
	inline constexpr FLazyName MalformedEdit(TEXT("malformed-edit"));
	inline constexpr FLazyName EditAnchorMissing(TEXT("edit-anchor-missing"));
	inline constexpr FLazyName EditAnchorAmbiguous(TEXT("edit-anchor-ambiguous"));

	// --- Parsing and document structure ---
	inline constexpr FLazyName ParseFailed(TEXT("parse-failed"));
	inline constexpr FLazyName UnknownTopLevelForm(TEXT("unknown-top-level-form"));
	inline constexpr FLazyName MissingDocumentName(TEXT("missing-document-name"));
	inline constexpr FLazyName InvalidDocumentName(TEXT("invalid-document-name"));
	inline constexpr FLazyName DuplicateDocument(TEXT("duplicate-document"));
	inline constexpr FLazyName ScopedWriteNotSingle(TEXT("scoped-write-not-single"));
	inline constexpr FLazyName ScopedWriteWrongHead(TEXT("scoped-write-wrong-head"));
	inline constexpr FLazyName ScopedWriteRenamed(TEXT("scoped-write-renamed"));
	inline constexpr FLazyName SubgraphNotTopLevel(TEXT("subgraph-not-top-level"));
	inline constexpr FLazyName MultipleGraphForms(TEXT("multiple-graph-forms"));
	inline constexpr FLazyName EmbeddedSubgraphsUnsupported(TEXT("embedded-subgraphs-unsupported"));
	inline constexpr FLazyName InvalidSubgraphName(TEXT("invalid-subgraph-name"));

	// --- Entry deletion tombstones ---
	inline constexpr FLazyName MalformedDeleteTombstone(TEXT("malformed-delete-tombstone"));
	inline constexpr FLazyName DeleteConflictsWithEntry(TEXT("delete-conflicts-with-entry"));
	inline constexpr FLazyName DeleteNotSupported(TEXT("delete-not-supported"));
	inline constexpr FLazyName MainDocumentUndeletable(TEXT("main-document-undeletable"));
	inline constexpr FLazyName EventDeleteNeedsScope(TEXT("event-delete-needs-scope"));

	// --- Names and references ---
	inline constexpr FLazyName MalformedBind(TEXT("malformed-bind"));
	inline constexpr FLazyName InvalidBindName(TEXT("invalid-bind-name"));
	inline constexpr FLazyName DuplicateBindName(TEXT("duplicate-bind-name"));
	inline constexpr FLazyName NameCollision(TEXT("name-collision"));
	inline constexpr FLazyName UnknownReference(TEXT("unknown-reference"));
	inline constexpr FLazyName CyclicAlias(TEXT("cyclic-alias"));
	inline constexpr FLazyName AliasNoSource(TEXT("alias-no-source"));
	inline constexpr FLazyName MultiSourceSingleRequired(TEXT("multi-source-single-required"));
	inline constexpr FLazyName ClassPathNeedsQuotes(TEXT("class-path-needs-quotes"));

	// --- Node calls and arguments ---
	inline constexpr FLazyName UnknownNodeType(TEXT("unknown-node-type"));
	inline constexpr FLazyName MissingNodeType(TEXT("missing-node-type"));
	inline constexpr FLazyName InvalidCallHead(TEXT("invalid-call-head"));
	inline constexpr FLazyName MalformedArguments(TEXT("malformed-arguments"));
	inline constexpr FLazyName KeywordMissingValue(TEXT("keyword-missing-value"));
	inline constexpr FLazyName DuplicateKeyword(TEXT("duplicate-keyword"));
	inline constexpr FLazyName PositionalAfterKeyword(TEXT("positional-after-keyword"));
	inline constexpr FLazyName MalformedMeta(TEXT("malformed-meta"));
	inline constexpr FLazyName TooManyPositionals(TEXT("too-many-positionals"));
	inline constexpr FLazyName NoPositionalPins(TEXT("no-positional-pins"));
	inline constexpr FLazyName UnknownPin(TEXT("unknown-pin"));
	inline constexpr FLazyName UnknownProperty(TEXT("unknown-property"));
	inline constexpr FLazyName UnknownExecOutput(TEXT("unknown-exec-output"));
	inline constexpr FLazyName UnknownArrivalPin(TEXT("unknown-arrival-pin"));
	inline constexpr FLazyName ArrivalPinRequired(TEXT("arrival-pin-required"));
	inline constexpr FLazyName NodeRefTakesKeywordsOnly(TEXT("node-ref-takes-keywords-only"));
	inline constexpr FLazyName ClassMetaNotLoadable(TEXT("class-meta-not-loadable"));
	inline constexpr FLazyName ClassMetaNotApplicable(TEXT("class-meta-not-applicable"));
	inline constexpr FLazyName WildcardPinValue(TEXT("wildcard-pin-value"));
	inline constexpr FLazyName PinValueRejected(TEXT("pin-value-rejected"));
	inline constexpr FLazyName ValueFormMisplaced(TEXT("value-form-misplaced"));
	inline constexpr FLazyName EmptyExpression(TEXT("empty-expression"));
	inline constexpr FLazyName AddComponentExhausted(TEXT("add-component-exhausted"));

	// --- Data sources (data-flow dialects) ---
	inline constexpr FLazyName NotADataSource(TEXT("not-a-data-source"));
	inline constexpr FLazyName InlineCallAsSource(TEXT("inline-call-as-source"));
	inline constexpr FLazyName MalformedPinRef(TEXT("malformed-pin-ref"));
	inline constexpr FLazyName RerouteOnlyOutPin(TEXT("reroute-only-out-pin"));
	inline constexpr FLazyName SugarNotSupported(TEXT("sugar-not-supported"));
	inline constexpr FLazyName MalformedOutput(TEXT("malformed-output"));

	// --- Reroutes (PCG) ---
	inline constexpr FLazyName MalformedReroute(TEXT("malformed-reroute"));
	inline constexpr FLazyName InvalidRerouteName(TEXT("invalid-reroute-name"));
	inline constexpr FLazyName RerouteMultiSource(TEXT("reroute-multi-source"));
	inline constexpr FLazyName RerouteSelfSource(TEXT("reroute-self-source"));
	inline constexpr FLazyName RerouteCreateFailed(TEXT("reroute-create-failed"));
	inline constexpr FLazyName RerouteNameTaken(TEXT("reroute-name-taken"));
	inline constexpr FLazyName UsageNeedsDeclaration(TEXT("usage-needs-declaration"));

	// --- Params, inputs, outputs (signature sections) ---
	inline constexpr FLazyName MalformedParamDecl(TEXT("malformed-param-decl"));
	inline constexpr FLazyName DuplicateParam(TEXT("duplicate-param"));
	inline constexpr FLazyName UnknownParameter(TEXT("unknown-parameter"));
	inline constexpr FLazyName ParamAddFailed(TEXT("param-add-failed"));
	inline constexpr FLazyName UnsupportedParamType(TEXT("unsupported-param-type"));
	inline constexpr FLazyName ParamsMisplaced(TEXT("params-misplaced"));
	inline constexpr FLazyName MalformedPinDecl(TEXT("malformed-pin-decl"));

	// --- Statements and control flow (exec dialects) ---
	inline constexpr FLazyName StatementNotList(TEXT("statement-not-list"));
	inline constexpr FLazyName UnreachableCode(TEXT("unreachable-code"));
	inline constexpr FLazyName BreakOutsideLoop(TEXT("break-outside-loop"));
	inline constexpr FLazyName ElseNotLast(TEXT("else-not-last"));
	inline constexpr FLazyName MissingCondition(TEXT("missing-condition"));
	inline constexpr FLazyName MalformedFor(TEXT("malformed-for"));
	inline constexpr FLazyName MalformedRange(TEXT("malformed-range"));
	inline constexpr FLazyName MalformedSwitch(TEXT("malformed-switch"));
	inline constexpr FLazyName MalformedCase(TEXT("malformed-case"));
	inline constexpr FLazyName BindNeedsNodeCall(TEXT("bind-needs-node-call"));
	inline constexpr FLazyName BindNoOutput(TEXT("bind-no-output"));
	inline constexpr FLazyName MultiBindCountMismatch(TEXT("multi-bind-count-mismatch"));
	inline constexpr FLazyName ReturnCountMismatch(TEXT("return-count-mismatch"));
	inline constexpr FLazyName SugarArity(TEXT("sugar-arity"));
	inline constexpr FLazyName MalformedComponent(TEXT("malformed-component"));
	inline constexpr FLazyName UnsupportedComponent(TEXT("unsupported-component"));
	inline constexpr FLazyName MalformedDelegate(TEXT("malformed-delegate"));
	inline constexpr FLazyName UnknownDelegateEvent(TEXT("unknown-delegate-event"));
	inline constexpr FLazyName NoDelegateOutput(TEXT("no-delegate-output"));
	inline constexpr FLazyName TrailingNoteInvalid(TEXT("trailing-note-invalid"));

	// --- (goto ...) / :!label statement labels (exec dialects) ---
	inline constexpr FLazyName MalformedGoto(TEXT("malformed-goto"));
	inline constexpr FLazyName GotoUnknownLabel(TEXT("goto-unknown-label"));
	inline constexpr FLazyName GotoNoExecInput(TEXT("goto-no-exec-input"));
	inline constexpr FLazyName DuplicateLabel(TEXT("duplicate-label"));

	// --- Cross-scope (stale ...) references (Blueprint) ---
	inline constexpr FLazyName MalformedStaleRef(TEXT("malformed-stale-ref"));
	inline constexpr FLazyName StaleRefMisplaced(TEXT("stale-ref-misplaced"));
	inline constexpr FLazyName StaleUnknownBinding(TEXT("stale-unknown-binding"));
	inline constexpr FLazyName StaleAmbiguousBinding(TEXT("stale-ambiguous-binding"));
	inline constexpr FLazyName StaleEntryOutsideScope(TEXT("stale-entry-outside-scope"));
	inline constexpr FLazyName StaleNotAParameter(TEXT("stale-not-a-parameter"));

	// --- Entries and graphs ---
	inline constexpr FLazyName UnknownEntry(TEXT("unknown-entry"));
	inline constexpr FLazyName EntrySharesNodes(TEXT("entry-shares-nodes"));
	inline constexpr FLazyName FnGraphMissing(TEXT("fn-graph-missing"));
	inline constexpr FLazyName NoEventGraph(TEXT("no-event-graph"));
	inline constexpr FLazyName EntryCreateFailed(TEXT("entry-create-failed"));
	inline constexpr FLazyName CompileErrors(TEXT("compile-errors"));

	// --- Read failures: no faithful DSL representation exists ---
	inline constexpr FLazyName UnresolvedNodeType(TEXT("unresolved-node-type"));
	inline constexpr FLazyName ExecReentry(TEXT("exec-reentry"));
	inline constexpr FLazyName ExecArrivalUnspellable(TEXT("exec-arrival-unspellable"));
	inline constexpr FLazyName TunnelEscape(TEXT("tunnel-escape"));
	inline constexpr FLazyName MultiGateUnsupported(TEXT("multigate-unsupported"));
	inline constexpr FLazyName CollapsedGraphUnreadable(TEXT("collapsed-graph-unreadable"));
	inline constexpr FLazyName StaleUnbound(TEXT("stale-unbound"));
	inline constexpr FLazyName BreakUnspellable(TEXT("break-unspellable"));
	inline constexpr FLazyName MakeUnspellable(TEXT("make-unspellable"));
	inline constexpr FLazyName SplitTupleMismatch(TEXT("split-tuple-mismatch"));
	inline constexpr FLazyName ComponentAttrCollision(TEXT("component-attr-collision"));
	inline constexpr FLazyName ValueNotRepresentable(TEXT("value-not-representable"));

	// --- Apply failures: an editor operation refused or failed ---
	inline constexpr FLazyName NodeCreateFailed(TEXT("node-create-failed"));
	inline constexpr FLazyName NodeDeleteFailed(TEXT("node-delete-failed"));
	inline constexpr FLazyName GraphDeleteFailed(TEXT("graph-delete-failed"));
	inline constexpr FLazyName ConnectFailed(TEXT("connect-failed"));
	inline constexpr FLazyName DisconnectFailed(TEXT("disconnect-failed"));
	inline constexpr FLazyName NoteSetFailed(TEXT("note-set-failed"));
	inline constexpr FLazyName PuritySetFailed(TEXT("purity-set-failed"));
	inline constexpr FLazyName PinGrowFailed(TEXT("pin-grow-failed"));
	inline constexpr FLazyName SwitchCaseSetFailed(TEXT("switch-case-set-failed"));
	inline constexpr FLazyName DelegateEventFailed(TEXT("delegate-event-failed"));
	inline constexpr FLazyName CommentBoxFailed(TEXT("comment-box-failed"));
	inline constexpr FLazyName RenameFailed(TEXT("rename-failed"));
	inline constexpr FLazyName SubgraphCreateFailed(TEXT("subgraph-create-failed"));
	inline constexpr FLazyName SubgraphStillReferenced(TEXT("subgraph-still-referenced"));
	inline constexpr FLazyName IoNodeUndeletable(TEXT("io-node-undeletable"));
	inline constexpr FLazyName GraphNotFound(TEXT("graph-not-found"));
	inline constexpr FLazyName InputNodeMissing(TEXT("input-node-missing"));
	inline constexpr FLazyName OutputNodeMissing(TEXT("output-node-missing"));
	inline constexpr FLazyName UnknownNodeId(TEXT("unknown-node-id"));
	inline constexpr FLazyName NodeNotInGraph(TEXT("node-not-in-graph"));
	inline constexpr FLazyName IncompatiblePins(TEXT("incompatible-pins"));

	// --- Internal invariants: the graph or conversion bookkeeping is in an invalid state ---
	inline constexpr FLazyName InternalInvariant(TEXT("internal-invariant"));
	inline constexpr FLazyName NodeInfoUnreadable(TEXT("node-info-unreadable"));
	inline constexpr FLazyName KnotCycle(TEXT("knot-cycle"));
	inline constexpr FLazyName TunnelCycle(TEXT("tunnel-cycle"));
	inline constexpr FLazyName DataflowCycle(TEXT("dataflow-cycle"));
	inline constexpr FLazyName PinIndexOutOfRange(TEXT("pin-index-out-of-range"));
	inline constexpr FLazyName SplitPinModelMismatch(TEXT("split-pin-model-mismatch"));
	inline constexpr FLazyName MalformedGraph(TEXT("malformed-graph"));
	inline constexpr FLazyName PaletteLookupFailed(TEXT("palette-lookup-failed"));
	inline constexpr FLazyName ReshapeLostPin(TEXT("reshape-lost-pin"));
	inline constexpr FLazyName UnhandledDelta(TEXT("unhandled-delta"));
	// --- Internal failure aggregation and transaction rollback ---
	inline constexpr FLazyName SuppressedFailures(TEXT("suppressed-failures"));
	inline constexpr FLazyName RollbackUnverified(TEXT("rollback-unverified"));
}
