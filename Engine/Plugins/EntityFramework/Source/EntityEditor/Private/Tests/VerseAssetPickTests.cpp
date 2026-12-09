// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetData.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "TedsAssetDataColumns.h"
#include "Templates/Function.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "Widgets/VerseAssetPropertyWidget.h"

namespace UE::EntityEditor::VerseAssetPick::Tests
{
	using namespace UE::Editor::DataStorage;

	// The setup the cases below share; each case removes the rows it added with RemoveRows.
	struct FVerseAssetPickFixture
	{
		ICoreProvider* Storage = nullptr;
		RelationTypeHandle InheritsFromRelation = InvalidRelationTypeHandle;
		RelationTypeHandle TypeAssetRelation = InvalidRelationTypeHandle;
		const UStruct* BaseType = nullptr;
		RowHandle BaseRow = InvalidRowHandle;
		TableHandle Table = InvalidTableHandle;
		TableHandle AssetTable = InvalidTableHandle;
		FString PackageRoot;
		FRowHandleArray Rows;

		// False when the case can't run, either after reporting an error or because there are no type rows.
		bool Initialize(FAutomationTestBase& Test)
		{
			Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			if (!Test.TestNotNull(TEXT("TEDS is available"), Storage))
			{
				return false;
			}
			InheritsFromRelation = Storage->FindRelationType(TypeInfo::TypeInheritsFromRelationName);
			TypeAssetRelation = Storage->FindRelationType(UE::Editor::AssetData::VerseTypeAssetRelationName);
			if (!Test.TestTrue(TEXT("The type relation is registered"), Storage->IsValidRelationType(InheritsFromRelation))
				|| !Test.TestTrue(TEXT("The Verse type asset relation is registered"), Storage->IsValidRelationType(TypeAssetRelation)))
			{
				return false;
			}
			// Type rows only exist while the type-info integration is enabled.
			BaseType = UObject::StaticClass();
			BaseRow = Storage->LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKey(BaseType));
			if (!Storage->IsRowAssigned(BaseRow))
			{
				Test.AddInfo(TEXT("Skipped: no type row for UObject."));
				return false;
			}

			Table = FindOrRegisterTable(FName("VerseAssetPickTest"), { FTypedElementLabelColumn::StaticStruct() });
			// Shaped like the asset registry's rows, which carry the asset data an unreflected pick is decided on.
			AssetTable = FindOrRegisterTable(FName("VerseAssetPickAssetTest"), { FAssetTag::StaticStruct(), FAssetDataColumn_Experimental::StaticStruct(), FTypedElementLabelColumn::StaticStruct() });
			PackageRoot = FString::Printf(TEXT("/Temp/VerseAssetPick_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
			return true;
		}

		void RemoveRows()
		{
			for (RowHandle Row : Rows.GetRows())
			{
				if (Storage->IsRowAvailable(Row))
				{
					Storage->RemoveRow(Row);
				}
			}
			Rows.Reset();
		}

		TableHandle FindOrRegisterTable(const FName TableName, TConstArrayView<const UScriptStruct*> Columns) const
		{
			const TableHandle Existing = Storage->FindTable(TableName);
			return Existing != InvalidTableHandle ? Existing : Storage->RegisterTable(Columns, TableName);
		}

		RowHandle AddRow()
		{
			const RowHandle Row = Storage->AddRow(Table);
			Rows.Add(Row);
			return Row;
		}

		// Unique to the run, so a rule can single the asset out.
		FAssetData MakeAssetData(const TCHAR* AssetName) const
		{
			const FString PackageName = PackageRoot / AssetName;
			return FAssetData(FName(*PackageName), FName(*PackageRoot), FName(AssetName), UObject::StaticClass()->GetClassPathName());
		}

		RowHandle AddAssetRow(const FAssetData& AssetData)
		{
			const RowHandle Row = Storage->AddRow(AssetTable, [this, &AssetData](RowHandle NewRow)
				{
					Storage->GetColumn<FAssetDataColumn_Experimental>(NewRow)->AssetData = AssetData;
				});
			Rows.Add(Row);
			return Row;
		}

		// A Verse asset row below ParentRow that refers to AssetRow.
		RowHandle AddVerseAssetRow(RowHandle ParentRow, RowHandle AssetRow)
		{
			const RowHandle Row = AddRow();
			Storage->CreateRelation(InheritsFromRelation, Row, ParentRow);
			Storage->CreateRelation(TypeAssetRelation, Row, AssetRow);
			Storage->AddColumn<FVerseAssetTag>(Row);
			return Row;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseAssetPickResolvePickReflectedTest, "System.Engine.EntityFramework.VerseAssetPick.ResolvePickReflected", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FVerseAssetPickResolvePickReflectedTest::RunTest(const FString& Parameters)
	{
		FVerseAssetPickFixture Fixture;
		ON_SCOPE_EXIT
		{
			Fixture.RemoveRows();
		};
		if (!Fixture.Initialize(*this))
		{
			// A skipped case only logged info, so it still passes.
			return !HasAnyErrors();
		}
		const ICoreProvider& Storage = *Fixture.Storage;
		const UStruct* BaseType = Fixture.BaseType;

		// Accepting every asset shows a reflected asset never falls back to the unreflected rule.
		const TFunction<EVerseAssetMatch(const FAssetData&)> AcceptAnyAsset = [](const FAssetData&)
			{
				return EVerseAssetMatch::Accepted;
			};

		const RowHandle AssetRow = Fixture.AddAssetRow(Fixture.MakeAssetData(TEXT("Reflected")));
		const RowHandle VerseRow = Fixture.AddVerseAssetRow(Fixture.BaseRow, AssetRow);
		TestEqual(TEXT("A reflected asset is accepted"), ResolvePick(Storage, BaseType, AssetRow, {}, AcceptAnyAsset), EVerseAssetMatch::Accepted);
		TestEqual(TEXT("A reflected asset is accepted without an unreflected rule"), ResolvePick(Storage, BaseType, AssetRow, {}, {}), EVerseAssetMatch::Accepted);

		// Stands in for an access rule refusing the asset's only Verse asset row.
		const TFunction<bool(RowHandle)> RejectVerseRow = [VerseRow](RowHandle Row)
			{
				return Row != VerseRow;
			};
		TestEqual(TEXT("A reflected asset whose only Verse asset row is refused is not accessible"), ResolvePick(Storage, BaseType, AssetRow, RejectVerseRow, AcceptAnyAsset), EVerseAssetMatch::NotAccessible);

		// Stands in for the root type of another hierarchy.
		const RowHandle OtherRootRow = Fixture.AddRow();
		const RowHandle OutsideAssetRow = Fixture.AddAssetRow(Fixture.MakeAssetData(TEXT("Outside")));
		const RowHandle OutsideRow = Fixture.AddVerseAssetRow(OtherRootRow, OutsideAssetRow);
		TestFalse(TEXT("The other hierarchy doesn't reach the base type"), Storage.IsDescendantOf(Fixture.InheritsFromRelation, OutsideRow, Fixture.BaseRow, /*bIncludeSelf=*/true));
		TestEqual(TEXT("An asset reflected outside the hierarchy is not accepted"), ResolvePick(Storage, BaseType, OutsideAssetRow, {}, AcceptAnyAsset), EVerseAssetMatch::NotAccepted);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseAssetPickResolvePickRowFilterTest, "System.Engine.EntityFramework.VerseAssetPick.ResolvePickRowFilter", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FVerseAssetPickResolvePickRowFilterTest::RunTest(const FString& Parameters)
	{
		FVerseAssetPickFixture Fixture;
		ON_SCOPE_EXIT
		{
			Fixture.RemoveRows();
		};
		if (!Fixture.Initialize(*this))
		{
			// A skipped case only logged info, so it still passes.
			return !HasAnyErrors();
		}
		const ICoreProvider& Storage = *Fixture.Storage;
		const UStruct* BaseType = Fixture.BaseType;

		const RowHandle AssetRow = Fixture.AddAssetRow(Fixture.MakeAssetData(TEXT("Shared")));
		const RowHandle FirstRow = Fixture.AddVerseAssetRow(Fixture.BaseRow, AssetRow);
		const RowHandle SecondRow = Fixture.AddVerseAssetRow(Fixture.BaseRow, AssetRow);

		TSet<RowHandle> RejectedRows = { FirstRow };
		const TFunction<bool(RowHandle)> AccessFilter = [&RejectedRows](RowHandle Row)
			{
				return !RejectedRows.Contains(Row);
			};

		// A refused Verse asset row doesn't hide the other one, whichever of the two is visited first.
		TestEqual(TEXT("An asset whose first Verse asset row is refused is accepted"), ResolvePick(Storage, BaseType, AssetRow, AccessFilter, {}), EVerseAssetMatch::Accepted);
		RejectedRows = { SecondRow };
		TestEqual(TEXT("An asset whose second Verse asset row is refused is accepted"), ResolvePick(Storage, BaseType, AssetRow, AccessFilter, {}), EVerseAssetMatch::Accepted);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseAssetPickResolvePickUnreflectedTest, "System.Engine.EntityFramework.VerseAssetPick.ResolvePickUnreflected", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FVerseAssetPickResolvePickUnreflectedTest::RunTest(const FString& Parameters)
	{
		FVerseAssetPickFixture Fixture;
		ON_SCOPE_EXIT
		{
			Fixture.RemoveRows();
		};
		if (!Fixture.Initialize(*this))
		{
			// A skipped case only logged info, so it still passes.
			return !HasAnyErrors();
		}
		ICoreProvider& Storage = *Fixture.Storage;
		const UStruct* BaseType = Fixture.BaseType;

		const FAssetData AssetData = Fixture.MakeAssetData(TEXT("Unreflected"));
		const RowHandle AssetRow = Fixture.AddAssetRow(AssetData);
		// Stands in for the rule a property applies to assets Verse doesn't reflect.
		EVerseAssetMatch RuleMatch = EVerseAssetMatch::Accepted;
		const TFunction<EVerseAssetMatch(const FAssetData&)> UnreflectedRule = [&RuleMatch](const FAssetData&)
			{
				return RuleMatch;
			};

		TestEqual(TEXT("An unreflected asset the rule accepts is accepted"), ResolvePick(Storage, BaseType, AssetRow, {}, UnreflectedRule), EVerseAssetMatch::Accepted);
		RuleMatch = EVerseAssetMatch::NotAccessible;
		TestEqual(TEXT("An unreflected asset the rule finds inaccessible is not accessible"), ResolvePick(Storage, BaseType, AssetRow, {}, UnreflectedRule), EVerseAssetMatch::NotAccessible);
		RuleMatch = EVerseAssetMatch::NotAccepted;
		TestEqual(TEXT("An unreflected asset the rule refuses is not accepted"), ResolvePick(Storage, BaseType, AssetRow, {}, UnreflectedRule), EVerseAssetMatch::NotAccepted);

		// The rule accepts the asset from here on, so each refusal below comes from ResolvePick itself.
		RuleMatch = EVerseAssetMatch::Accepted;
		TestEqual(TEXT("An unset rule takes no unreflected asset"), ResolvePick(Storage, BaseType, AssetRow, {}, {}), EVerseAssetMatch::NotAccepted);
		TestEqual(TEXT("A null base type takes no asset"), ResolvePick(Storage, nullptr, AssetRow, {}, UnreflectedRule), EVerseAssetMatch::NotAccepted);
		// The type-info integration adds no rows for structs.
		const UStruct* UnmappedType = FTypedElementLabelColumn::StaticStruct();
		if (TestFalse(TEXT("The struct type has no type row"), Storage.IsRowAssigned(Storage.LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKey(UnmappedType)))))
		{
			TestEqual(TEXT("A base type without a row takes no asset"), ResolvePick(Storage, UnmappedType, AssetRow, {}, UnreflectedRule), EVerseAssetMatch::NotAccepted);
		}

		// Carries the asset's data, so only the missing asset tag sets it apart.
		const RowHandle UntaggedRow = Fixture.AddRow();
		Storage.AddColumn(UntaggedRow, FAssetDataColumn_Experimental{ .AssetData = AssetData });
		TestEqual(TEXT("A row without the asset tag is not accepted"), ResolvePick(Storage, BaseType, UntaggedRow, {}, UnreflectedRule), EVerseAssetMatch::NotAccepted);
		return true;
	}
} // namespace UE::EntityEditor::VerseAssetPick::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
