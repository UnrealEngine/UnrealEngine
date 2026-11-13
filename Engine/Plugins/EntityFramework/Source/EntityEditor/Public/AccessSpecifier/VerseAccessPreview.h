// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Columns/VerseAccessSpecifierColumns.h"
#include "DataStorage/Handles.h"
#include "Experimental/UnifiedError/UnifiedError.h"
#include "Misc/Optional.h"
#include "Templates/ValueOrError.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

// Errors returned by the access preview functions below.
UE_DECLARE_ERROR_MODULE(ENTITYEDITOR_API, UE::EntityEditor::AccessSpecifier);
UE_DECLARE_ERROR(ENTITYEDITOR_API, UE::EntityEditor::AccessSpecifier, 1, ScopeRowUnavailable,
	"Row {Row} is not an available scope row.", (uint64, Row, 0));

/**
 * An access preview shows content as seen from another Verse path, kept separate from the editing scope content is edited in. It never
 * changes where new content goes. Details properties it marks are read-only while comparing.
 */
namespace UE::EntityEditor::AccessSpecifier
{
	/**
	 * Whether previewing content as another Verse path is available from ScopeRow: the user has Epic developer permission and access specifiers
	 * are enforced.
	 */
	UE_INTERNAL ENTITYEDITOR_API bool IsAccessPreviewAvailable(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		FTedsRowHandle ScopeRow);

	/**
	 * The access preview in effect for ScopeRow. The default when none is published or it isn't available, and inactive if the previewed row has
	 * gone away. Errors when ScopeRow isn't available.
	 */
	UE_INTERNAL ENTITYEDITOR_API TValueOrError<FVerseAccessPreviewColumn, UE::UnifiedError::FError> GetAccessPreview(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		FTedsRowHandle ScopeRow);

	/**
	 * Publishes AccessPreview on ScopeRow, for it and the scopes under it. Sets the row content is checked from to match the mode: the Verse
	 * path root, which only sees public content, for As Published. Only writes when it changes. Errors when ScopeRow isn't available.
	 */
	UE_INTERNAL ENTITYEDITOR_API TValueOrError<void, UE::UnifiedError::FError> SetAccessPreview(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		FTedsRowHandle ScopeRow,
		const FVerseAccessPreviewColumn& AccessPreview);

	/**
	 * Whether the previewed path can see Row and every row above it, as CanReachValueFieldFromScope checks from that path, and why not when it
	 * can't. It sees a value as its base type, so a visible supertype is enough. Allowed while no preview is active.
	 */
	UE_INTERNAL ENTITYEDITOR_API UE::Editor::DataStorage::FVerseAccessDecision GetAccessPreviewDecision(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		FTedsRowHandle EditingContextRow,
		FTedsRowHandle Row,
		const FVerseAccessPreviewColumn& AccessPreview);

	/**
	 * The mark the table viewer cell CellWidgetRow should have, when the previewed path can't see DataRow, the row it shows. The scope is the one
	 * the cell's table viewer widget row is related to through IUiProvider::WidgetScopeRelationName. Unset when the cell shouldn't be marked: the
	 * previewed path sees DataRow, the table viewer has no scope, or its preview isn't set to Mark.
	 */
	UE_INTERNAL ENTITYEDITOR_API TOptional<UE::Editor::DataStorage::FVerseAccessDecision> EvaluateCellAccessPreviewMark(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		FTedsRowHandle CellWidgetRow,
		FTedsRowHandle DataRow);

	/** The decision Row, a component tree row or an outliner cell's widget row, is marked with. Unset when it isn't marked. */
	TOptional<UE::Editor::DataStorage::FVerseAccessDecision> GetAccessPreviewMark(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		FTedsRowHandle Row);

	/** Marks Row with Decision, replacing any earlier mark, or unmarks it when Decision is unset. */
	UE_INTERNAL ENTITYEDITOR_API void SetAccessPreviewMark(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		FTedsRowHandle Row,
		const TOptional<UE::Editor::DataStorage::FVerseAccessDecision>& Decision);
}
