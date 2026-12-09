// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseFields/VerseFieldsFactory.h"

#include "DataStorage/CommonTypes.h"
#include "DataStorage/MapKey.h"
#include "DataStorage/Queries/Conditions.h"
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

	const FFieldRelationTypes Relations = RegisterFieldRelationTypes(DataStorage);
	VerseFieldOfRelationHandle = Relations.VerseFieldOf;
	VerseFieldValueOfRelationHandle = Relations.VerseFieldValueOf;

	FieldTable = DataStorage.RegisterTable(
		{
			FTedsDynamicFieldTag::StaticStruct(),
			FObjectValueNameColumn::StaticStruct() // For reinstancing workflow before verse::entity holds data
		},
		{ Queries::TRelation(VerseFieldOfRelationHandle), Queries::TRelation(VerseFieldValueOfRelationHandle) },
		FieldTableName,
		FTableRegistrationOptions{});

	EntityFieldTable = DataStorage.RegisterTable(
		{ FTedsEntityFieldTag::StaticStruct() }, EntityFieldTableName, FTableRegistrationOptions{ .SourceTable = FieldTable });
	ComponentFieldTable = DataStorage.RegisterTable(
		{ FTedsComponentFieldTag::StaticStruct() }, ComponentFieldTableName, FTableRegistrationOptions{ .SourceTable = FieldTable });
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
