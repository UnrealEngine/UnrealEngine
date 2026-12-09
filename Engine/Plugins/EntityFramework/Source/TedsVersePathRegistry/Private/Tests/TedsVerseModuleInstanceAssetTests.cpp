// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsVerseModuleInstanceFactory.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Assets/AssetTypes.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Engine/StaticMesh.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "TedsAssetDataColumns.h"
#include "TedsVersePathRegistryColumns.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "VerseFields/VerseFieldsAPI.h"

namespace UE::Editor::DataStorage::VerseModuleInstances::Tests
{
	class FModuleAssetRelationsCommand final : public IAutomationLatentCommand
	{
	public:
		FModuleAssetRelationsCommand(FAutomationTestBase& InTest, ICoreProvider& InStorage)
			: Test(InTest)
			, Storage(InStorage)
			, FirstAsset(NewObject<verse::mesh>())
			, SecondAsset(NewObject<verse::mesh>())
			, StartTime(FPlatformTime::Seconds())
		{
			const FString Root = FString::Printf(TEXT("/Temp/TedsVerseModuleAsset_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
			FirstPath = FSoftObjectPath(Root + TEXT("/First.First"));
			SecondPath = FSoftObjectPath(Root + TEXT("/Second.Second"));
			RenamedPath = FSoftObjectPath(Root + TEXT("/Renamed.Renamed"));
		}

		virtual ~FModuleAssetRelationsCommand() override
		{
			Storage.RemoveRowMapping(AssetData::MappingDomain, FMapKeyView(FirstPath));
			Storage.RemoveRowMapping(AssetData::MappingDomain, FMapKeyView(SecondPath));
			Storage.RemoveRowMapping(AssetData::MappingDomain, FMapKeyView(RenamedPath));
			for (RowHandle Row : Rows)
			{
				if (Storage.IsRowAvailable(Row))
				{
					Storage.RemoveRow(Row);
				}
			}
		}

		virtual bool Update() override
		{
			if (FPlatformTime::Seconds() - StartTime > 15.0)
			{
				Test.AddError(TEXT("Timed out waiting for the shared Verse asset resolver."));
				return true;
			}

			switch (Phase)
			{
			case EPhase::Initialize:
				Initialize();
				Phase = EPhase::ReservedTarget;
				return false;
			case EPhase::ReservedTarget:
				if (++WaitFrames < 3)
				{
					return false;
				}
				Test.TestTrue(TEXT("A reserved target keeps the pending request"), Storage.HasColumns<FUnresolvedVerseAssetRelationColumn>(FirstRow));
				Test.TestEqual(TEXT("A reserved target is not linked"), Storage.GetRelationObject(Relation, FirstRow), InvalidRowHandle);
				Test.TestTrue(TEXT("Materialize the reserved target"), Storage.AddRow(FirstTarget, Table));
				Phase = EPhase::SharedTarget;
				return false;
			case EPhase::SharedTarget:
				if (!IsLinked(FirstRow, FirstTarget) || !IsLinked(SecondRow, FirstTarget) || !IsLinked(OtherSourceRow, FirstTarget))
				{
					return false;
				}
				ValidateSharedTarget();
				FirstAsset->SetAssetPath(SecondPath.ToString());
				ReconcileAsset(Storage, FirstRow, *FirstAsset.Get());
				Test.TestEqual(TEXT("Retargeting clears the previous link before resolution"), Storage.GetRelationObject(Relation, FirstRow), InvalidRowHandle);
				Test.TestTrue(TEXT("Retargeting leaves the other instance linked"), IsLinked(SecondRow, FirstTarget));
				SecondTarget = AddRow();
				Storage.MapRow(AssetData::MappingDomain, FMapKey(SecondPath), SecondTarget);
				Phase = EPhase::Retargeted;
				return false;
			case EPhase::Retargeted:
				if (!IsLinked(FirstRow, SecondTarget))
				{
					return false;
				}
				ValidateReplacementAndRename();
				Phase = EPhase::RecreatedTarget;
				return false;
			case EPhase::RecreatedTarget:
				if (!IsLinked(FirstRow, SecondTarget) || !IsLinked(SecondRow, FirstTarget))
				{
					return false;
				}
				Test.TestEqual(TEXT("Destroyed target cleaned the generic source relation"), Storage.GetRelationObject(Relation, OtherSourceRow), InvalidRowHandle);
				Storage.RemoveRow(FirstRow);
				Test.TestTrue(TEXT("Removing an instance preserves its backing asset"), Storage.IsRowAssigned(SecondTarget));
				Test.TestFalse(TEXT("Removing an instance cleans its asset relation"), Storage.HasRelationSubject(Relation, SecondTarget));
				return true;
			}
			return true;
		}

	private:
		enum class EPhase : uint8
		{
			Initialize,
			ReservedTarget,
			SharedTarget,
			Retargeted,
			RecreatedTarget
		};

		RowHandle AddRow()
		{
			const RowHandle Row = Storage.AddRow(Table);
			Rows.Add(Row);
			return Row;
		}

		RowHandle AddInstance(verse::asset& Instance)
		{
			const RowHandle Row = AddRow();
			Storage.AddColumn<FVerseModuleInstanceTag>(Row);
			Storage.AddColumn(Row, FTypedElementUObjectColumn{ .Object = &Instance });
			ReconcileAsset(Storage, Row, Instance);
			return Row;
		}

		bool IsLinked(RowHandle Subject, RowHandle Object) const
		{
			return Storage.GetRelationObject(Relation, Subject) == Object;
		}

		void Initialize()
		{
			const FName TableName("VerseModuleInstanceAssetTest");
			Table = Storage.FindTable(TableName);
			if (Table == InvalidTableHandle)
			{
				Table = Storage.RegisterTable({ FTypedElementLabelColumn::StaticStruct() }, TableName);
			}
			Relation = Storage.FindRelationType(AssetData::VerseTypeAssetRelationName);
			ValueRelation = UE::EntityEditor::VerseFields::FindFieldValueOfRelationType(Storage);

			const TStrongObjectPtr<UStaticMesh> NonAsset(NewObject<UStaticMesh>());
			const RowHandle NonAssetRow = AddRow();
			ReconcileAsset(Storage, NonAssetRow, *NonAsset.Get());
			Test.TestFalse(TEXT("Non-Verse assets are not tagged"), Storage.HasColumns<FVerseAssetTag>(NonAssetRow));

			const TStrongObjectPtr<verse::material> MaterialAsset(NewObject<verse::material>());
			// Written as reflection-based editors write it, so the material setter's async load doesn't run ahead of the check below.
			FSoftObjectProperty* AssetProperty = FindFProperty<FSoftObjectProperty>(UVerseAssetPtr::StaticClass(), UVerseAssetPtr::GetSoftObjectPathPropertyName());
			check(AssetProperty);
			AssetProperty->SetPropertyValue_InContainer(MaterialAsset.Get(), FSoftObjectPtr(FirstPath));
			const RowHandle MaterialRow = AddRow();
			ReconcileAsset(Storage, MaterialRow, *MaterialAsset.Get());
			Test.TestTrue(TEXT("A material's path is the assigned path"), MaterialAsset->GetSoftObjectPath() == FirstPath);
			Test.TestNull(TEXT("The material backing asset was not loaded"), MaterialAsset->Get(false));

			FirstAsset->SetAssetPath(FString());
			FirstRow = AddInstance(*FirstAsset.Get());
			Test.TestTrue(TEXT("Empty-path Verse assets are tagged"), Storage.HasColumns<FVerseAssetTag>(FirstRow));
			Test.TestFalse(TEXT("An empty path does not request a relation"), Storage.HasColumns<FUnresolvedVerseAssetRelationColumn>(FirstRow));
			FirstAsset->SetAssetPath(FirstPath);
			ReconcileAsset(Storage, FirstRow, *FirstAsset.Get());
			Test.TestTrue(TEXT("An assigned path is the wrapper path"), FirstAsset->GetSoftObjectPath() == FirstPath);
			Test.TestTrue(TEXT("An assigned path requests a relation"), Storage.HasColumns<FUnresolvedVerseAssetRelationColumn>(FirstRow));
			FirstAsset->SetAssetPath(FirstPath.ToString());
			ReconcileAsset(Storage, FirstRow, *FirstAsset.Get());
			SecondAsset->SetAssetPath(FirstPath.ToString());
			SecondRow = AddInstance(*SecondAsset.Get());

			OtherSourceRow = AddRow();
			Storage.AddColumn<FVerseAssetTag>(OtherSourceRow);
			Storage.AddColumn(OtherSourceRow, FUnresolvedVerseAssetRelationColumn{ .AssetPath = FirstPath });

			DeclarationRow = AddRow();
			Storage.CreateRelation(ValueRelation, FirstRow, DeclarationRow);
			FirstTarget = Storage.ReserveRow();
			Rows.Add(FirstTarget);
			Storage.MapRow(AssetData::MappingDomain, FMapKey(FirstPath), FirstTarget);
		}

		void ValidateSharedTarget()
		{
			TArray<RowHandle> Subjects;
			Storage.GetRelationSubjects(Relation, FirstTarget, Subjects);
			Test.TestEqual(TEXT("Instance, material and generic Verse sources share the asset"), Subjects.Num(), 4);
			Test.TestEqual(TEXT("Each Verse source has at most one asset"), Storage.CreateRelation(Relation, FirstRow, AddRow()), InvalidRowHandle);
			Test.TestFalse(TEXT("The shared resolver consumes pending requests"), Storage.HasColumns<FUnresolvedVerseAssetRelationColumn>(FirstRow));
			Test.TestNull(TEXT("The first backing asset was not loaded"), FirstAsset->Get(false));
			Test.TestNull(TEXT("The second backing asset was not loaded"), SecondAsset->Get(false));
			Test.TestEqual(TEXT("The declaration relation is unchanged"), Storage.GetRelationObject(ValueRelation, FirstRow), DeclarationRow);
			ReconcileAsset(Storage, FirstRow, *FirstAsset.Get());
			Test.TestTrue(TEXT("A reconcile with the same path keeps the relation"), IsLinked(FirstRow, FirstTarget));
			Test.TestFalse(TEXT("A reconcile with the same path requeues nothing"), Storage.HasColumns<FUnresolvedVerseAssetRelationColumn>(FirstRow));
		}

		void ValidateReplacementAndRename()
		{
			FirstAsset->SetAssetPath(FString());
			ReconcileAsset(Storage, FirstRow, *FirstAsset.Get());
			Test.TestEqual(TEXT("Clearing the wrapper path removes its link"), Storage.GetRelationObject(Relation, FirstRow), InvalidRowHandle);
			Test.TestFalse(TEXT("Clearing the wrapper path cancels pending resolution"), Storage.HasColumns<FUnresolvedVerseAssetRelationColumn>(FirstRow));

			Storage.RemoveRow(FirstRow);
			FirstAsset.Reset(NewObject<verse::mesh>());
			FirstAsset->SetAssetPath(SecondPath.ToString());
			FirstRow = AddInstance(*FirstAsset.Get());

			Storage.RemapRow(AssetData::MappingDomain, FMapKeyView(FirstPath), FMapKey(RenamedPath));
			ReconcileAsset(Storage, SecondRow, *SecondAsset.Get());
			Test.TestFalse(TEXT("A rename unlinks until the wrapper path follows"), IsLinked(SecondRow, FirstTarget));

			Storage.RemoveRowMapping(AssetData::MappingDomain, FMapKeyView(RenamedPath));
			Storage.RemoveRow(FirstTarget);
			ReconcileAsset(Storage, SecondRow, *SecondAsset.Get());
			Test.TestTrue(TEXT("Explicit reconciliation requeues the missing backing asset"), Storage.HasColumns<FUnresolvedVerseAssetRelationColumn>(SecondRow));
			FirstTarget = AddRow();
			Storage.MapRow(AssetData::MappingDomain, FMapKey(FirstPath), FirstTarget);
		}

		FAutomationTestBase& Test;
		ICoreProvider& Storage;
		TStrongObjectPtr<verse::mesh> FirstAsset;
		TStrongObjectPtr<verse::mesh> SecondAsset;
		TArray<RowHandle> Rows;
		FSoftObjectPath FirstPath;
		FSoftObjectPath SecondPath;
		FSoftObjectPath RenamedPath;
		TableHandle Table = InvalidTableHandle;
		RelationTypeHandle Relation = InvalidRelationTypeHandle;
		RelationTypeHandle ValueRelation = InvalidRelationTypeHandle;
		RowHandle FirstRow = InvalidRowHandle;
		RowHandle SecondRow = InvalidRowHandle;
		RowHandle OtherSourceRow = InvalidRowHandle;
		RowHandle DeclarationRow = InvalidRowHandle;
		RowHandle FirstTarget = InvalidRowHandle;
		RowHandle SecondTarget = InvalidRowHandle;
		EPhase Phase = EPhase::Initialize;
		int32 WaitFrames = 0;
		double StartTime;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseModuleInstanceAssetRelationsTest, "Editor.DataStorage.VerseModuleInstances.AssetRelations", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FVerseModuleInstanceAssetRelationsTest::RunTest(const FString& Parameters)
	{
		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!TestNotNull(TEXT("TEDS is available"), Storage))
		{
			return false;
		}
		if (!TestNotNull(TEXT("The module-instance factory is registered"), Storage->FindFactory<UTedsVerseModuleInstanceFactory>())
			|| !TestTrue(TEXT("The shared asset relation is registered"), Storage->IsValidRelationType(Storage->FindRelationType(AssetData::VerseTypeAssetRelationName)))
			|| !TestTrue(TEXT("The value relation is registered"), UE::EntityEditor::VerseFields::FindFieldValueOfRelationType(*Storage) != InvalidRelationTypeHandle))
		{
			return false;
		}
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FModuleAssetRelationsCommand>(*this, *Storage));
		return true;
	}

	class FModuleTypeHierarchyCommand final : public IAutomationLatentCommand
	{
	public:
		FModuleTypeHierarchyCommand(FAutomationTestBase& InTest, ICoreProvider& InStorage)
			: Test(InTest)
			, Storage(InStorage)
			, StartTime(FPlatformTime::Seconds())
		{
		}

		virtual ~FModuleTypeHierarchyCommand() override
		{
			if (Storage.IsRowAvailable(InstanceRow))
			{
				Storage.RemoveRow(InstanceRow);
			}
		}

		virtual bool Update() override
		{
			if (FPlatformTime::Seconds() - StartTime > 15.0)
			{
				Test.AddError(TEXT("Timed out waiting for the type instance relation."));
				return true;
			}

			if (InstanceRow == InvalidRowHandle)
			{
				const FName TableName("VerseModuleInstanceTypeHierarchyTest");
				TableHandle Table = Storage.FindTable(TableName);
				if (Table == InvalidTableHandle)
				{
					Table = Storage.RegisterTable({ FTypedElementLabelColumn::StaticStruct() }, TableName);
				}
				Relation = Storage.FindRelationType(TypeInfo::TypeInheritsFromRelationName);
				ClassRow = Storage.LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKey(verse::mesh::StaticClass()));

				InstanceRow = Storage.AddRow(Table);
				Storage.AddColumn(InstanceRow, FTypedElementClassTypeInfoColumn{ .TypeInfo = verse::mesh::StaticClass() });
				Storage.AddColumns<FTypeInstanceTag, FTypeInfoRequiresRelationUpdateTag>(InstanceRow);
				return false;
			}

			if (!Storage.HasRelation(Relation, InstanceRow, ClassRow))
			{
				return false;
			}

			TArray<RowHandle> Bases;
			Storage.GetRelationObjects(Relation, InstanceRow, Bases);
			Test.TestEqual(TEXT("An instance inherits from its class row only"), Bases.Num(), 1);
			Test.TestFalse(TEXT("A linked instance no longer requests a relation pass"), Storage.HasColumns<FTypeInfoRequiresRelationUpdateTag>(InstanceRow));
			Storage.RemoveRow(InstanceRow);
			Test.TestTrue(TEXT("Removing an instance preserves its class row"), Storage.IsRowAssigned(ClassRow));
			return true;
		}

	private:
		FAutomationTestBase& Test;
		ICoreProvider& Storage;
		RelationTypeHandle Relation = InvalidRelationTypeHandle;
		RowHandle ClassRow = InvalidRowHandle;
		RowHandle InstanceRow = InvalidRowHandle;
		double StartTime;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseModuleInstanceTypeHierarchyTest, "Editor.DataStorage.VerseModuleInstances.TypeHierarchy", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FVerseModuleInstanceTypeHierarchyTest::RunTest(const FString& Parameters)
	{
		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!TestNotNull(TEXT("TEDS is available"), Storage)
			|| !TestTrue(TEXT("The type relation is registered"), Storage->IsValidRelationType(Storage->FindRelationType(TypeInfo::TypeInheritsFromRelationName))))
		{
			return false;
		}
		// Type rows only exist while the type-info integration is enabled.
		if (!Storage->IsRowAssigned(Storage->LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKey(verse::mesh::StaticClass()))))
		{
			AddInfo(TEXT("Skipped: no type row for verse::mesh."));
			return true;
		}
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FModuleTypeHierarchyCommand>(*this, *Storage));
		return true;
	}
}

#endif
