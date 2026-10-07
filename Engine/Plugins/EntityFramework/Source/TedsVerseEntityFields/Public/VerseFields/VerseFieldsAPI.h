// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once


#include "DataStorage/CommonTypes.h"
#include "DataStorage/Handles.h"

class UClass;
class UObject;

#define UE_API TEDSVERSEENTITYFIELDS_API

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	struct IQueryContext;
}

namespace UE::EntityEditor::VerseFields
{
	using UE::Editor::DataStorage::RowHandle;

	/**
	 * Returns true when the teds.VerseEntityFields.Enable CVar is non-zero. External callers
	 * should gate every Field-row mutation and any helper that mirrors the retire pattern with
	 * this query so disabling the CVar matches pre-feature behaviour bit for bit.
	 */
	UE_API bool IsEnabled();

	/**
	 * Find or create a Field row representing a verse entity sub-entity.
	 * Callable from non-processor contexts.
	 * Returns the Field row on success
	 * InvalidRowHandle when the CVar is disabled or when ParentEntityRow / EntityRow is unassigned.
	 */
	UE_API RowHandle FindOrCreateEntityFieldRow(
		UE::Editor::DataStorage::ICoreProvider& DataStorage,
		RowHandle ParentEntityRow,
		RowHandle EntityRow,
		UClass* EntityClass,
		FName EntityFName);

	/**
	 * Processor-callback overload: called from within an IQueryContext.
	 * Cross-row work is dispatched via IQueryContext::PushCommand.
	 */
	UE_API RowHandle FindOrCreateEntityFieldRow(
		UE::Editor::DataStorage::IQueryContext& Context,
		RowHandle ParentEntityRow,
		RowHandle EntityRow,
		UClass* EntityClass,
		FName EntityFName);

	/** Find or create a Field row representing a verse component. */
	UE_API RowHandle FindOrCreateComponentFieldRow(
		UE::Editor::DataStorage::ICoreProvider& DataStorage,
		RowHandle ParentEntityRow,
		RowHandle ComponentRow,
		UClass* KeyClass,
		FName ComponentFName);

	/** Processor-callback overload. */
	UE_API RowHandle FindOrCreateComponentFieldRow(
		UE::Editor::DataStorage::IQueryContext& Context,
		RowHandle ParentEntityRow,
		RowHandle ComponentRow,
		UClass* KeyClass,
		FName ComponentFName);

	/**
	 * The Field row whose value object is ValueRow (via VerseFieldValueOf). At most one such row
	 * exists per value; the relation is not registered exclusive, so the adopt path maintains the
	 * invariant manually and this query takes the first linked row. Returns InvalidRowHandle when
	 * the CVar is disabled, ValueRow is unassigned, or no Field row is linked.
	 */
	UE_API RowHandle FindFieldRowForValue(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle ValueRow);

	/**
	 * Whether this value was added to its owner rather than inherited through archetype initialization.
	 * An absent override record preserves the existing permissive behavior and returns true.
	 * Cooked packages don't save the override record, so their values are judged by archetype instead.
	 * Independent of field registration and whether an access setting was authored.
	 */
	UE_API bool IsFieldDeclaredHere(const UObject& ValueObject);

	/**
	 * True when FieldRow speaks for its Verse field's declaration: the subobject it points at was added
	 * on the object that owns it rather than copied from that object's archetype. A row exists per
	 * subobject, so an inherited presence has one too; this is the gate on both seeding an access column
	 * and offering the specifier for edit, since a derived prefab must not retarget what its parent declared.
	 *
	 * Answered from the value object's overridable-serialization record. An object with no record is
	 * reported as declared here, so true means "added here, or nothing on record says otherwise", and it
	 * does not imply the row has an access column. False when the CVar is disabled, FieldRow is
	 * unassigned, the VerseFieldValueOf relation is unregistered, or the value object cannot be resolved.
	 */
	UE_API bool IsFieldDeclaredHere(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		RowHandle FieldRow);

	/**
	 * Dispatched once per reinstancing pass from verse::entity::OnObjectsReInstantiated.
	 * Transfers entity-side relations from old rows onto new rows. No-op when CVar disabled.
	 */
	UE_API void OnObjectsReinstancedForVerseRows(
		const TMap<UObject*, UObject*>& OldToNewMap);

	/**
	 * Severs only the VerseFieldValueOf relations where ValueRow is the Subject (value-child).
	 * The Field row itself is left alive (its VerseFieldOf parent link survives).
	 * Safe to call with an unassigned or invalid row. No-op when CVar disabled.
	 */
	UE_API void SeverVerseFieldValueOfRelations(
		UE::Editor::DataStorage::ICoreProvider& DataStorage,
		RowHandle ValueRow);

	/**
	 * The row-mapping domain used to track Field rows that are pending reinstancing adoption.
	 * Populated by AddPendingFieldRow; consumed by ClaimPendingFieldRow and the ESQ cleanup
	 * processor. Key = reserved/new RowHandle; Value = Field RowHandle.
	 */
	UE_API extern const FName VerseFieldPendingDomain;

}

#undef UE_API
