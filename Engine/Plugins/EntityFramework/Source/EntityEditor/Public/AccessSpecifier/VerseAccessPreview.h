// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Columns/VerseAccessSpecifierColumns.h"
#include "DataStorage/Handles.h"
#include "Experimental/UnifiedError/UnifiedError.h"
#include "Internationalization/Text.h"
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
 * An access preview shows content as seen from another Verse path, kept separate from the editing scope content is edited in. It only
 * changes what is shown, never what can be edited or where new content goes.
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
	 * gone away or, for Scoped, is no longer a module or domain. Errors when ScopeRow isn't available.
	 */
	UE_INTERNAL ENTITYEDITOR_API TValueOrError<FVerseAccessPreviewColumn, UE::UnifiedError::FError> GetAccessPreview(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		FTedsRowHandle ScopeRow);

	/**
	 * Publishes AccessPreview on ScopeRow, for it and the scopes under it. Sets the row content is checked from to match the mode: the Verse
	 * path root, which only sees public content, for Public, and ScopedVerseRow for Scoped when it's a module or domain. Only writes when it
	 * changes. Errors when ScopeRow isn't available.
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
	 * Marks the table viewer cell CellWidgetRow when the previewed path can't see DataRow, the row it shows, and unmarks it otherwise. The scope is
	 * the one the cell's table viewer widget row is related to through IUiProvider::WidgetScopeRelationName. Cells are only marked while that
	 * scope's preview is set to Mark.
	 */
	UE_INTERNAL ENTITYEDITOR_API void UpdateCellAccessPreviewMark(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		FTedsRowHandle CellWidgetRow,
		FTedsRowHandle DataRow);

	/**
	 * Marks Row, a component tree row or an outliner cell's widget row, as one the previewed path can't see in Mode, for the reason Decision gives.
	 * Replaces any earlier mark.
	 */
	void SetAccessPreviewMark(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		FTedsRowHandle Row,
		const UE::Editor::DataStorage::FVerseAccessDecision& Decision,
		EVerseAccessPreviewMode Mode);

	/** Removes Row's mark, if it has one. */
	void ClearAccessPreviewMark(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		FTedsRowHandle Row);

	/** Whether Row is marked because the previewed path can't see it. */
	bool IsAccessPreviewMarked(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		FTedsRowHandle Row);

	/** How Row's mark reads, such as "(Hidden)". Empty when Row isn't marked. */
	FText GetAccessPreviewMarkLabel(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		FTedsRowHandle Row);

	/** Why the previewed path can't see Row, for its mark's tooltip. Empty when Row isn't marked. */
	FText GetAccessPreviewMarkToolTip(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		FTedsRowHandle Row);
}
