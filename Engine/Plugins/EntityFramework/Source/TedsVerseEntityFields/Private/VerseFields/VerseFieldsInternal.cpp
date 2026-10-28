// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseFieldsInternal.h"

#include "VerseFields/VerseFieldsAPI.h"
#include "VerseFieldsFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "VerseFields/VerseFieldsColumns.h"

namespace UE::EntityEditor::VerseFields
{
	//--------------------------------------------------------------------------
	// Pending-reinstancing map
	//--------------------------------------------------------------------------

	const FName VerseFieldPendingDomain = FName(VerseFieldPendingDomainStr);
	
	static void DestroyFieldRowAndItsRelations(Editor::DataStorage::ICoreProvider& Storage, RowHandle FieldRow)
	{
		using namespace Editor::DataStorage;
		const UVerseEntityFieldsFactory* Factory = Storage.FindFactory<UVerseEntityFieldsFactory>();
		if (!ensureMsgf(Factory, TEXT("Missing VerseEntityFieldsFactory")))
		{
			return;
		}
		const RelationTypeHandle VerseFieldOfHandle = Factory->VerseFieldOfRelationHandle;
		const RelationTypeHandle VerseFieldValueOfHandle = Factory->VerseFieldValueOfRelationHandle;

		if (VerseFieldOfHandle != InvalidRelationTypeHandle)
		{
			TArray<RowHandle, TInlineAllocator<64>> Parents;
			Storage.ForEachRelationObject(VerseFieldOfHandle, FieldRow,
				[&Parents](RowHandle ParentRow)
				{
					Parents.Add(ParentRow);
				});
			for (RowHandle ParentRow : Parents)
			{
				Storage.DestroyRelation(VerseFieldOfHandle, FieldRow, ParentRow);
			}
		}

		if (VerseFieldValueOfHandle != InvalidRelationTypeHandle)
		{
			TArray<RowHandle, TInlineAllocator<64>> Values;
			Storage.ForEachRelationSubject(VerseFieldValueOfHandle, FieldRow,
				[&Values](RowHandle ValueRow)
				{
					Values.Add(ValueRow);
				});
			for (RowHandle ValueRow : Values)
			{
				Storage.DestroyRelation(VerseFieldValueOfHandle, ValueRow, FieldRow);
			}
		}

		Storage.RemoveRow(FieldRow);
	}

	void AddPendingFieldRow(Editor::DataStorage::ICoreProvider& Storage, RowHandle FieldRow, RowHandle OldValueRow, RowHandle NewRow)
	{
		using namespace Editor::DataStorage;
		if (!IsEnabled())
		{
			return;
		}

		// Sever the VerseFieldValueOf(OldValueRow → FieldRow) relation
		const UVerseEntityFieldsFactory* Factory = Storage.FindFactory<UVerseEntityFieldsFactory>();
		if (!ensureMsgf(Factory, TEXT("Missing VerseEntityFieldsFactory")))
		{
			return;
		}
		const RelationTypeHandle VerseFieldValueOfHandle = Factory->VerseFieldValueOfRelationHandle;
		if (VerseFieldValueOfHandle != InvalidRelationTypeHandle
			&& Storage.IsRowAssigned(OldValueRow))
		{
			Storage.DestroyRelation(VerseFieldValueOfHandle, OldValueRow, FieldRow);
		}

		// Guard against double-registration for the same NewRow key.
		const RowHandle ExistingFieldRow = Storage.LookupMappedRow(VerseFieldPendingDomain, FMapKeyView(NewRow.AsNumber()));
		if (ExistingFieldRow != InvalidRowHandle && ExistingFieldRow != FieldRow)
		{
			// A different Field row was already pending for this new row. Retire the stale one.
			UE_LOGF(LogTemp, Warning, "[VerseFields] Double-registration for pending NewRow %llu; retiring stale FieldRow %llu.", NewRow.AsNumber(), ExistingFieldRow.AsNumber());
			Storage.RemoveRowMapping(VerseFieldPendingDomain, FMapKeyView(NewRow.AsNumber()));
			DestroyFieldRowAndItsRelations(Storage, ExistingFieldRow);
		}
		else if (ExistingFieldRow == FieldRow)
		{
			// Already registered
			return;
		}

		// Register pending entry.
		Storage.MapRow(VerseFieldPendingDomain, FMapKey(NewRow.AsNumber()), FieldRow);
		Storage.AddColumn(FieldRow, FVerseFieldPendingReinstancingColumn{ .NewRow = FTedsRowHandle(NewRow) });
	}

	RowHandle ClaimPendingFieldRow(Editor::DataStorage::ICoreProvider& Storage, RowHandle NewRow)
	{
		using namespace Editor::DataStorage;
		if (!IsEnabled())
		{
			return InvalidRowHandle;
		}

		const RowHandle FieldRow = Storage.LookupMappedRow(VerseFieldPendingDomain, FMapKeyView(NewRow.AsNumber()));
		if (FieldRow == InvalidRowHandle)
		{
			return InvalidRowHandle;
		}

		Storage.RemoveRowMapping(VerseFieldPendingDomain, FMapKeyView(NewRow.AsNumber()));
		Storage.RemoveColumn(FieldRow, FVerseFieldPendingReinstancingColumn::StaticStruct());
		return FieldRow;
	}
}
