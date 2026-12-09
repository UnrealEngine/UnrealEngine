// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "DataStorage/Handles.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"
#include "VerseFields/VerseFieldsAPI.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace UE::EntityEditor::VerseFields
{
	using UE::Editor::DataStorage::RowHandle;

	/** String literal used to construct VerseFieldPendingDomain. */
	inline constexpr const TCHAR* VerseFieldPendingDomainStr = TEXT("VerseFieldPending");

	/**
	 * The row-mapping domain used to track Field rows that are pending reinstancing adoption.
	 * Populated by AddPendingFieldRow; consumed by ClaimPendingFieldRow and the cleanup processor.
	 * Key = reserved/new RowHandle; Value = Field RowHandle.
	 */
	extern const FName VerseFieldPendingDomain;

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

	/**
	 * Drops FieldRow's pending-reinstancing state without going through its NewRow key: removes
	 * FVerseFieldPendingReinstancingColumn and the VerseFieldPendingDomain mapping, if that mapping
	 * still points at FieldRow. Call when a Field row is adopted by name while still parked, so the
	 * stale-pending cleanup processor doesn't destroy it. No-op if the column is absent or VerseFields is disabled.
	 */
	void ReleasePendingFieldRow(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle FieldRow);

	/**
	 * Releases FieldRow's pending-reinstancing state, destroys its VerseFieldOf and VerseFieldValueOf relations and
	 * removes the row, all synchronously. Releasing first keeps a later claim from returning the dead row.
	 */
	void DestroyFieldRowAndItsRelations(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle FieldRow);

	/** Tags every assigned VerseFieldOf owner of FieldRows with FVerseFieldMayHaveOrphansTag. Call when the fields lose or may lose their value link. */
	void MarkFieldRowOwnersMayHaveOrphans(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RelationTypeHandle VerseFieldOfHandle,
		TConstArrayView<RowHandle> FieldRows);

	/** Max archetype links followed to find a field's declaration. Guards against cycles. */
	inline constexpr int32 VerseFieldMaxArchetypeDepth = 64;
}

namespace UE::EntityEditor::VerseFields::Private
{
	/** The access level authored on this exact row, without looking up the declaration. Unset when it has none. */
	TOptional<EVerseAccessLevel> FindAuthoredFieldAccess(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle FieldRow,
		EVerseFieldAccessVerb Verb);

	/** Authors Access on this exact row without the declaration check; unset removes it. FieldRow must be a Field row. */
	void WriteAuthoredFieldAccess(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle FieldRow,
		EVerseFieldAccessVerb Verb,
		const TOptional<EVerseAccessLevel>& Access);
}
