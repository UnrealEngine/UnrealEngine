// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SWidget.h"

/**
 * Manages bidirectional mapping between SWidget instances and short reference
 * strings used by the SlateInspector snapshot and action tools.
 *
 * # Reset-per-snapshot model
 *
 * This cache follows the establised approach such as Playwright's accessibility snapshots:
 * every call to FSlateInspectorSnapshotRenderer::Render() calls Reset() first,
 * then the tree walk assigns fresh refs from scratch (b1, b2, tb1, ...).
 * Counters restart at 1 each time, so refs are small, dense, and predictable.
 *
 * A ref is valid from the moment a snapshot is taken until the next snapshot
 * replaces it.  The expected workflow is:
 *
 *   1. Take a snapshot  -> refs are assigned (b1, b2, tb1, ...)
 *   2. Perform actions   -> Click("b2"), Type("tb1", "hello")
 *   3. Take a new snapshot -> all previous refs are invalidated, new ones assigned
 *
 * This means callers must NOT cache refs across snapshots. Each snapshot is a
 * self-contained view of the widget tree with its own ref namespace.
 *
 * # Rational
 *
 * - Compact refs: counters restart at 1 each pass, so refs stay small (b1 not b847).
 * - Minimal stale refs: the full rebuild removes entries orphaned by prior
 *   snapshots.  Between snapshots, destroyed widgets may leave expired weak
 *   pointers — ResolveRef() returns nullptr for those.
 * - Deterministic ordering: identical widget trees produce identical ref assignments,
 *   making snapshots diff-friendly and easier for LLMs to reason about.
 * - Simplicity: no pruning heuristics, no garbage collection, no ref-reuse logic.
 *
 * The trade-off is that refs are ephemeral: they only survive until the next
 * snapshot. Expectation is that the caller always takes a fresh snapshot before acting,
 * so refs never need long-term stability.
 */
class FSlateInspectorRefCache
{
public:

	SLATEINSPECTOR_API static FSlateInspectorRefCache& Get();

	/**
	 * Returns existing ref or assigns a new one using the role prefix.
	 *
	 * The role prefix determines the ref format: "b" for buttons produces
	 * b1, b2, b3, etc.  Within a single snapshot pass, the same widget
	 * always gets the same ref (deduplication via WidgetToRef lookup).
	 *
	 * @param Widget      The widget to assign a ref to.
	 * @param RolePrefix  Short prefix derived from the widget's role (e.g., "b", "tb", "cb").
	 * @return The assigned ref string (e.g., "b3").
	 */
	SLATEINSPECTOR_API FString GetOrAssignRef(TSharedRef<SWidget> Widget, const FString& RolePrefix);

	/**
	 * Resolves a ref string back to a live widget.
	 *
	 * Returns nullptr if the ref is unknown or the widget has been destroyed
	 * since the last snapshot.
	 */
	SLATEINSPECTOR_API TSharedPtr<SWidget> ResolveRef(const FString& Ref) const;

	/**
	 * Clears all mappings and resets counters to zero.
	 *
	 * Called at the start of each snapshot pass so that refs are assigned
	 * fresh from scratch. After Reset(), the next button encountered will
	 * be b1, the next textbox tb1, etc.
	 */
	SLATEINSPECTOR_API void Reset();

private:

	/** Widget -> ref string (deduplication within a single snapshot pass). */
	TMap<TWeakPtr<SWidget>, FString> WidgetToRef;

	/** Ref string -> widget (reverse lookup for action tools). */
	TMap<FString, TWeakPtr<SWidget>> RefToWidget;

	/** Per-role-prefix counters for generating sequential ref numbers. */
	TMap<FString, int32> RolePrefixCounters;
};
