// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/Pickers/VerseTypePicker/VerseAssetSelectionUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "TedsAssetDataColumns.h"

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/Function.h"
#include "UObject/Object.h"

namespace UE::Editor::AssetData::VerseAssetSelection::Tests
{
	using namespace UE::Editor::DataStorage;

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseAssetSelectionRowFilterTest, "Editor.DataStorage.AssetData.VerseAssetSelection.RowFilter", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FVerseAssetSelectionRowFilterTest::RunTest(const FString& Parameters)
	{
		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!TestNotNull(TEXT("TEDS is available"), Storage))
		{
			return false;
		}
		const RelationTypeHandle InheritsFromRelation = Storage->FindRelationType(TypeInfo::TypeInheritsFromRelationName);
		const RelationTypeHandle TypeAssetRelation = Storage->FindRelationType(VerseTypeAssetRelationName);
		if (!TestTrue(TEXT("The type relation is registered"), Storage->IsValidRelationType(InheritsFromRelation))
			|| !TestTrue(TEXT("The Verse type asset relation is registered"), Storage->IsValidRelationType(TypeAssetRelation)))
		{
			return false;
		}
		// Type rows only exist while the type-info integration is enabled.
		const UStruct* BaseType = UObject::StaticClass();
		const RowHandle BaseRow = Storage->LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKey(BaseType));
		if (!Storage->IsRowAssigned(BaseRow))
		{
			AddInfo(TEXT("Skipped: no type row for UObject."));
			return true;
		}

		const FName TableName("VerseAssetSelectionRowFilterTest");
		TableHandle Table = Storage->FindTable(TableName);
		if (Table == InvalidTableHandle)
		{
			Table = Storage->RegisterTable({ FTypedElementLabelColumn::StaticStruct() }, TableName);
		}

		TArray<RowHandle> Rows;
		ON_SCOPE_EXIT
		{
			for (RowHandle Row : Rows)
			{
				if (Storage->IsRowAvailable(Row))
				{
					Storage->RemoveRow(Row);
				}
			}
		};
		auto AddRow = [Storage, Table, &Rows]()
			{
				return Rows.Add_GetRef(Storage->AddRow(Table));
			};
		auto AddVerseAssetRow = [Storage, &AddRow, InheritsFromRelation, TypeAssetRelation, BaseRow](RowHandle AssetRow)
			{
				const RowHandle Row = AddRow();
				Storage->AddColumn<FVerseAssetTag>(Row);
				Storage->CreateRelation(InheritsFromRelation, Row, BaseRow);
				Storage->CreateRelation(TypeAssetRelation, Row, AssetRow);
				return Row;
			};

		// One asset reachable through two Verse asset rows, so resolving it has to choose the row the filter accepts.
		const RowHandle AssetRow = AddRow();
		const RowHandle FirstRow = AddVerseAssetRow(AssetRow);
		const RowHandle SecondRow = AddVerseAssetRow(AssetRow);

		// Stands in for the access rule a picker hands over.
		TSet<RowHandle> RejectedRows = { FirstRow };
		const TFunction<bool(RowHandle)> RowFilter = [&RejectedRows](RowHandle Row)
			{
				return !RejectedRows.Contains(Row);
			};

		TestFalse(TEXT("IsSelectable refuses a row the filter rejects"), IsSelectable(*Storage, BaseType, FirstRow, RowFilter));
		TestTrue(TEXT("IsSelectable allows the same row without a filter"), IsSelectable(*Storage, BaseType, FirstRow));
		TestTrue(TEXT("IsSelectable allows a row the filter accepts"), IsSelectable(*Storage, BaseType, SecondRow, RowFilter));

		// Rejecting each row in turn keeps the result independent of the order the asset's rows are visited in.
		TestEqual(TEXT("ResolveForAsset skips the rejected first row"), ResolveForAsset(*Storage, BaseType, AssetRow, RowFilter), SecondRow);
		RejectedRows = { SecondRow };
		TestEqual(TEXT("ResolveForAsset skips the rejected second row"), ResolveForAsset(*Storage, BaseType, AssetRow, RowFilter), FirstRow);

		RejectedRows.Add(FirstRow);
		TestEqual(TEXT("ResolveForAsset finds nothing when the filter rejects every row"), ResolveForAsset(*Storage, BaseType, AssetRow, RowFilter), InvalidRowHandle);
		TestNotEqual(TEXT("ResolveForAsset still finds a row without a filter"), ResolveForAsset(*Storage, BaseType, AssetRow), InvalidRowHandle);
		return true;
	}
} // namespace UE::Editor::AssetData::VerseAssetSelection::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
