// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseFields/VerseFieldsFactory.h"

#include "DataStorage/MapKey.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "VerseFields/VerseFieldsAPI.h"
#include "VerseFields/VerseFieldsColumns.h"
#include "VerseFields/VerseFieldsInternal.h"
#include "VerseFields/VerseFieldsRelations.h"

void UVerseEntityFieldsFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::EntityEditor::VerseFields;

	FieldTable = DataStorage.RegisterTable(
		{
			FTedsDynamicFieldTag::StaticStruct(),
			FObjectValueNameColumn::StaticStruct() // For reinstancing workflow before verse::entity holds data
		},
		FieldTableName);
}

void UVerseEntityFieldsFactory::RegisterHierarchies(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::EntityEditor::VerseFields;

	{
		FRelationRegistrationParams Params;
		Params.Name = VerseFieldOfRelationName;
		Params.Traits.Subject.bExclusive = false;
		Params.Traits.Subject.DestructionPolicy = FTedsRelationRoleTraits::EDestructionPolicy::CleanUp;
		Params.Traits.Object.bExclusive = false;
		Params.Traits.Object.DestructionPolicy = FTedsRelationRoleTraits::EDestructionPolicy::Cascade;
		Params.Traits.HierarchyMode = EHierarchyMode::Disabled;
		Params.bEnableSubjectChangedColumn = true;
		VerseFieldOfRelationHandle = DataStorage.RegisterRelationType(Params);
	}

	// VerseFieldValueOf: one value row per field row. The adopt path manually severs any
	// pre-existing link before creating a new one to uphold this invariant.
	{
		FRelationRegistrationParams Params;
		Params.Name = VerseFieldValueOfRelationName;
		Params.Traits.Subject.bExclusive = false;
		Params.Traits.Subject.DestructionPolicy = FTedsRelationRoleTraits::EDestructionPolicy::CleanUp;
		Params.Traits.Object.bExclusive = false;
		Params.Traits.Object.DestructionPolicy = FTedsRelationRoleTraits::EDestructionPolicy::CleanUp;
		Params.Traits.HierarchyMode = EHierarchyMode::Disabled;
		Params.bEnableSubjectChangedColumn = true;
		VerseFieldValueOfRelationHandle = DataStorage.RegisterRelationType(Params);
	}
}

void UVerseEntityFieldsFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::EntityEditor::VerseFields;

	if (!IsEnabled())
	{
		return;
	}

	DataStorage.RegisterQuery(
		Select(
			TEXT("Destroy stale pending reinstancing Field rows"),
			FProcessor(EQueryTickPhase::FrameEnd, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncDataStorageToExternal))
				.SetExecutionMode(EExecutionMode::GameThread),
			[&DataStorage](IQueryContext& Context, RowHandle FieldRow, const FVerseFieldPendingReinstancingColumn& Pending)
			{
				const RowHandle NewRow = RowHandle(Pending.NewRow);
				if (Context.IsRowAvailable(NewRow))
				{
					return;
				}

				Context.PushCommand([NewRow, &DataStorage]()
				{
					DataStorage.RemoveRowMapping(VerseFieldPendingDomain, FMapKeyView(NewRow.AsNumber()));
				});
				Context.RemoveRow(FieldRow);
			})
		.Compile());
}
