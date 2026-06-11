// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/Handles.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace UE::EntityEditor::VerseFields
{
	using UE::Editor::DataStorage::RowHandle;

	/** String literal used to construct VerseFieldPendingDomain. Module-internal use only. */
	inline constexpr const TCHAR* VerseFieldPendingDomainStr = TEXT("VerseFieldPending");

	/**
	 * Registers FieldRow in the pending-reinstancing map keyed by NewRow, and severs the
	 * VerseFieldValueOf(OldValueRow -> FieldRow) relation if OldValueRow is valid.
	 * Pass InvalidRowHandle for OldValueRow when there is no value-side relation to sever.
	 * Does nothing if VerseFields is disabled.
	 */
	void AddPendingFieldRow(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle FieldRow,
		RowHandle OldValueRow,
		RowHandle NewRow);

	/**
	 * Removes the pending-reinstancing entry for NewRow and returns the associated Field row.
	 * Returns InvalidRowHandle if no pending entry exists.
	 * The FVerseFieldPendingReinstancingColumn is removed from the Field row upon success.
	 * Does nothing (returns InvalidRowHandle) if VerseFields is disabled.
	 */
	RowHandle ClaimPendingFieldRow(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle NewRow);
}
