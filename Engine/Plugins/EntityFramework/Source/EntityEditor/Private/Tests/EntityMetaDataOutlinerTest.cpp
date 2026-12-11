// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Columns/EntityMetaDataColumns.h"
#include "DataStorage/Features.h"
#include "Editor.h"
#include "Elements/Columns/TedsRevisionControlColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementPackageColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Entity.h"
#include "EntityClassMetaData.h"
#include "EntityMetaDataStore.h"
#include "EntityPrefab.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "MetaDataOutliner/EntityMetaDataNodeColumn.h"
#include "MetaDataOutliner/EntityMetaDataOutlinerMirror.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "Queries/EntityMetaDataOutlinerFactory.h"
#include "Read/EntityMetaDataResolvedEntityTree.h"
#include "SceneGraph/SceneGraphEditorSubsystem.h"
#include "Tests/EntityMetaDataTestContentFolder.h"
#include "Tests/SceneGraphEditorSubsystemTestUtils.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::EntityEditor::MetaDataOutliner
{
	/** Gives the tests the resolvers of the mirror that only tests replace. */
	struct FEntityMetaDataOutlinerMirrorTestAccess
	{
		static void SetDeletedEntityResolver(FEntityMetaDataOutlinerMirror& InMirror, FEntityMetaDataOutlinerMirror::FDeletedEntityResolver InResolver)
		{
			InMirror.SetDeletedEntityResolver(MoveTemp(InResolver));
		}

		static void SetClassResolver(FEntityMetaDataOutlinerMirror& InMirror, FEntityMetaDataOutlinerMirror::FClassResolver InResolver)
		{
			InMirror.SetClassResolver(MoveTemp(InResolver));
		}
	};
}

namespace UE::EntityEditor::MetaDataOutliner::Tests
{
	using namespace UE::EntityMetaData;
	using UE::EntityMetaData::Read::FResolvedEntityId;
	using UE::EntityMetaData::Read::FResolvedEntityTree;
	using UE::EntityMetaData::Read::FResolvedEntityTreeOwnerAccess;
	using UE::Editor::DataStorage::ICoreProvider;
	using UE::Editor::DataStorage::RowHandle;
	using UE::Editor::DataStorage::InvalidRowHandle;
	using UE::Editor::DataStorage::InvalidTableHandle;

	static const TCHAR* WorldPackage = TEXT("/Temp/EntityMetaDataOutlinerTest");
	static const TCHAR* LevelPath = TEXT("/Temp/EntityMetaDataOutlinerTest.EntityMetaDataOutlinerTest:PersistentLevel.LevelEntity");
	static const TCHAR* APath = TEXT("/Temp/EntityMetaDataOutlinerTest.EntityMetaDataOutlinerTest:PersistentLevel.LevelEntity.A");
	static const TCHAR* BPath = TEXT("/Temp/EntityMetaDataOutlinerTest.EntityMetaDataOutlinerTest:PersistentLevel.LevelEntity.A.B");
	static const TCHAR* B2Path = TEXT("/Temp/EntityMetaDataOutlinerTest.EntityMetaDataOutlinerTest:PersistentLevel.LevelEntity.A.B2");
	static const TCHAR* DPath = TEXT("/Temp/EntityMetaDataOutlinerTest.EntityMetaDataOutlinerTest:PersistentLevel.LevelEntity.A.B.D");
	static const TCHAR* CPath = TEXT("/Temp/EntityMetaDataOutlinerTest.EntityMetaDataOutlinerTest:PersistentLevel.LevelEntity.C");

	/** The package C is saved in when a test saves it in a package of its own. */
	static const TCHAR* CPackage = TEXT("/Temp/EntityMetaDataOutlinerTest/C");

	/** A class that is not in memory until a test says so, and its package. */
	static const TCHAR* LateClassPackage = TEXT("/Temp/EntityMetaDataOutlinerTestLateClass");
	static const TCHAR* LateClassPath = TEXT("/Temp/EntityMetaDataOutlinerTestLateClass.LateClass");

	/** The world package, with one entity at each of the paths. */
	static FPackageContents MakeWorld(TConstArrayView<const TCHAR*> InPaths)
	{
		FPackageContents World;
		World.PackageName = FName(WorldPackage);
		for (const TCHAR* Path : InPaths)
		{
			World.Entities.AddDefaulted_GetRef().Path = FSoftObjectPath(Path);
		}
		return World;
	}

	/** A hand-made store and its tree, driven as UEntityWorldMetaData drives a world's tree: store events forwarded, flushed on demand. */
	struct FTreeHarness
	{
		FEntityMetaDataStore Store;
		FResolvedEntityTree Tree;
		FDelegateHandle ChangingHandle;

		/** InClassMetaData gives the tree the nodes that come from a prefab only; without it the tree has the store's entities only. */
		explicit FTreeHarness(const FPackageContents& InInitialContents, UEntityClassMetaData* InClassMetaData = nullptr)
			: Tree(Store, InClassMetaData)
		{
			Store.ApplyPackage(InInitialContents);
			ChangingHandle = Store.OnChanging().AddLambda([this](const FEntityMetaDataStore& InStore, const FEntityMetaDataPendingChanges& InPending)
			{
				FResolvedEntityTreeOwnerAccess::OnStoreChanging(Tree, InStore, InPending);
			});
		}

		~FTreeHarness()
		{
			Store.OnChanging().Remove(ChangingHandle);
		}

		/** Builds the tree on the store: one OnRebuilt with every node. */
		void Build()
		{
			FResolvedEntityTreeOwnerAccess::Build(Tree);
		}

		/** Applies the package and flushes the tree: one OnChanged with the nodes it changed. */
		void Apply(const FPackageContents& InContents)
		{
			FEntityMetaDataChanges Changes;
			Store.ApplyPackage(InContents, &Changes);
			FResolvedEntityTreeOwnerAccess::OnStoreChanged(Tree, Store, Changes);
			Tree.FlushPendingChanges();
		}

		FResolvedEntityId Find(const TCHAR* InPath) const
		{
			return Tree.FindByPath(FSoftObjectPath(InPath));
		}
	};

	BEGIN_DEFINE_SPEC(FEntityMetaDataOutlinerSpec, "SceneGraph.EntityMetaData.Outliner", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		ICoreProvider* Storage = nullptr;
		UE::Editor::DataStorage::TableHandle Table = UE::Editor::DataStorage::InvalidTableHandle;
		UE::Editor::DataStorage::FHierarchyHandle Hierarchy;

		/** The table of the rows standing in for loaded entities: no metadata tag, so that no outliner shows them. */
		UE::Editor::DataStorage::TableHandle EntityStandInTable = UE::Editor::DataStorage::InvalidTableHandle;

		/** Stands in for the level entity's row: the loaded entity row of the node that has no parent. Hidden, as the level entity's row is. */
		RowHandle LevelRow = InvalidRowHandle;

		/** Rows the test made to stand in for loaded entities; removed after each test. */
		TArray<RowHandle> TestRows;

		/** The stand-in rows whose entity counts as deleted when the row goes away. */
		TSet<RowHandle> DeletedEntityRows;

		/** A row standing in for a loaded entity. */
		RowHandle AddEntityRow();

		/** Hides or shows a row standing in for a loaded entity, as an editor mode does, and tells the mirror as the observers of the tag do. */
		void SetEntityRowHidden(FEntityMetaDataOutlinerMirror& InMirror, RowHandle InRow, bool bInHide);

		/** Removes a row standing in for a loaded entity, as its entity going away does. The mirror is told separately. */
		void RemoveEntityRow(RowHandle InRow);

		/** Removes the row as deleting its entity does, and tells the mirror. */
		void DeleteEntity(FEntityMetaDataOutlinerMirror& InMirror, RowHandle InRow);

		/** The deleted entity resolver of a mirror: the entities of the rows in DeletedEntityRows are deleted. */
		FEntityMetaDataOutlinerMirror::FDeletedEntityResolver MakeDeletedEntityResolver();

		RowHandle GetParentRow(RowHandle InRow) const;
		const FEntityMetaDataNodeColumn* GetNodeColumn(RowHandle InRow) const;
		bool IsHidden(RowHandle InRow) const;
		void TestRow(const TCHAR* InWhat, RowHandle InActual, RowHandle InExpected);
	END_DEFINE_SPEC(FEntityMetaDataOutlinerSpec)

	RowHandle FEntityMetaDataOutlinerSpec::AddEntityRow()
	{
		const RowHandle Row = Storage->AddRow(EntityStandInTable);
		TestRows.Add(Row);
		return Row;
	}

	void FEntityMetaDataOutlinerSpec::SetEntityRowHidden(FEntityMetaDataOutlinerMirror& InMirror, RowHandle InRow, bool bInHide)
	{
		if (bInHide)
		{
			Storage->AddColumns<FHideRowFromUITag>(InRow);
		}
		else
		{
			Storage->RemoveColumns<FHideRowFromUITag>(InRow);
		}
		InMirror.OnEntityRowHiddenChanged(InRow);
	}

	void FEntityMetaDataOutlinerSpec::RemoveEntityRow(RowHandle InRow)
	{
		Storage->RemoveRow(InRow);
		TestRows.Remove(InRow);
	}

	void FEntityMetaDataOutlinerSpec::DeleteEntity(FEntityMetaDataOutlinerMirror& InMirror, RowHandle InRow)
	{
		DeletedEntityRows.Add(InRow);
		RemoveEntityRow(InRow);
		InMirror.OnEntityRowRemoved(InRow);
	}

	FEntityMetaDataOutlinerMirror::FDeletedEntityResolver FEntityMetaDataOutlinerSpec::MakeDeletedEntityResolver()
	{
		return [this](RowHandle InEntityRow)
		{
			return DeletedEntityRows.Contains(InEntityRow);
		};
	}

	RowHandle FEntityMetaDataOutlinerSpec::GetParentRow(RowHandle InRow) const
	{
		return Storage->GetParentRow(Hierarchy, InRow);
	}

	const FEntityMetaDataNodeColumn* FEntityMetaDataOutlinerSpec::GetNodeColumn(RowHandle InRow) const
	{
		return Storage->GetColumn<FEntityMetaDataNodeColumn>(InRow);
	}

	bool FEntityMetaDataOutlinerSpec::IsHidden(RowHandle InRow) const
	{
		return Storage->HasColumns<FHideRowFromUITag>(InRow);
	}

	void FEntityMetaDataOutlinerSpec::TestRow(const TCHAR* InWhat, RowHandle InActual, RowHandle InExpected)
	{
		if (InActual != InExpected)
		{
			AddError(FString::Printf(TEXT("%s: row %llu, expected row %llu"), InWhat, InActual.AsNumber(), InExpected.AsNumber()));
		}
	}

	void FEntityMetaDataOutlinerSpec::Define()
	{
		BeforeEach([this]()
		{
			using namespace UE::Editor::DataStorage;
			Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			if (!TestNotNull(TEXT("TEDS is available"), Storage))
			{
				return;
			}
			Table = Storage->FindTable(UEntityMetaDataOutlinerFactory::TableName);
			TestTrue(TEXT("The metadata table is registered"), Table != InvalidTableHandle);
			Hierarchy = Storage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
			TestTrue(TEXT("The editor object hierarchy is registered"), Storage->IsValidHierarchyHandle(Hierarchy));
			static const FName EntityStandInTableName(TEXT("EntityMetaDataOutlinerTest_EntityStandIns"));
			EntityStandInTable = Storage->FindTable(EntityStandInTableName);
			if (EntityStandInTable == InvalidTableHandle)
			{
				EntityStandInTable = Storage->RegisterTable<FEntityMetaDataNodeColumn>(EntityStandInTableName);
			}
			TestTrue(TEXT("The table of the entity stand-ins is registered"), EntityStandInTable != InvalidTableHandle);
			TestRows.Reset();
			DeletedEntityRows.Reset();
			LevelRow = AddEntityRow();
			Storage->AddColumns<FHideRowFromUITag>(LevelRow);
		});

		AfterEach([this]()
		{
			if (Storage != nullptr)
			{
				Storage->BatchRemoveRows(TestRows);

				// The rows of the test packages, which a mirror leaves behind
				for (const TCHAR* PackageName : { WorldPackage, CPackage })
				{
					FString PackageFilePath;
					if (FEntityMetaDataOutlinerMirror::MakePackageFilePath(FName(PackageName), /*bInIsMapPackage=*/ false, PackageFilePath))
					{
						const RowHandle PackageRow = Storage->LookupMappedRow(UE::Editor::RevisionControl::MappingDomain, UE::Editor::DataStorage::FMapKeyView(PackageFilePath));
						if (Storage->IsRowAvailable(PackageRow))
						{
							Storage->RemoveRow(PackageRow);
						}
					}
				}
			}
			TestRows.Reset();
			LevelRow = InvalidRowHandle;
			Storage = nullptr;
		});

		It("CreatesOneRowPerNodeUnderTheLevelEntityRow", [this]()
		{
			if (Storage == nullptr || Table == InvalidTableHandle)
			{
				return;
			}
			FTreeHarness Harness(MakeWorld({ LevelPath, APath, BPath, CPath }));
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			Harness.Build();
			Mirror.QueueExistingNodes();
			Mirror.Tick();

			const FResolvedEntityId Root = Harness.Find(LevelPath);
			const RowHandle ARow = Mirror.FindRow(Harness.Find(APath));
			const RowHandle BRow = Mirror.FindRow(Harness.Find(BPath));
			const RowHandle CRow = Mirror.FindRow(Harness.Find(CPath));
			const RowHandle RootRow = Mirror.FindRow(Root);
			TestEqual(TEXT("One row per node"), Mirror.NumRows(), 4);
			TestTrue(TEXT("The level entity's node has a row, which is hidden"), Storage->IsRowAvailable(RootRow) && IsHidden(RootRow));
			if (const FEntityMetaDataNodeColumn* RootNodeColumn = GetNodeColumn(RootRow))
			{
				TestRow(TEXT("The level entity's node is linked to the level row"), RootNodeColumn->LoadedEntityRow, LevelRow);
			}
			TestTrue(TEXT("Rows for A, B and C"), Storage->IsRowAvailable(ARow) && Storage->IsRowAvailable(BRow) && Storage->IsRowAvailable(CRow));
			TestRow(TEXT("A is under the level row"), GetParentRow(ARow), LevelRow);
			TestRow(TEXT("C is under the level row"), GetParentRow(CRow), LevelRow);
			TestRow(TEXT("B is under A"), GetParentRow(BRow), ARow);
			TestTrue(TEXT("The rows carry the metadata tag"), Storage->HasColumns<FEntityMetaDataTag>(BRow));
			TestFalse(TEXT("An unloaded entity is shown"), IsHidden(BRow));
			TestFalse(TEXT("The hidden level row hides nothing under it"), IsHidden(ARow) || IsHidden(CRow));
			const FTypedElementLabelColumn* Label = Storage->GetColumn<FTypedElementLabelColumn>(BRow);
			if (TestNotNull(TEXT("B's row has a label"), Label))
			{
				TestEqual(TEXT("B's label is its name"), Label->Label, FString(TEXT("B")));
			}
			if (const FEntityMetaDataNodeColumn* NodeColumn = GetNodeColumn(BRow))
			{
				const FResolvedEntityId B = Harness.Find(BPath);
				TestTrue(TEXT("B's row names B's node"), NodeColumn->Node == B);
				TestFalse(TEXT("B is stored"), NodeColumn->bTemplateOnly);
				TestRow(TEXT("B has no entity row"), NodeColumn->LoadedEntityRow, InvalidRowHandle);
			}

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("GivesEachRowItsPackage", [this]()
		{
			using namespace UE::Editor::DataStorage;
			if (Storage == nullptr || Table == InvalidTableHandle || Storage->FindTable(PackageTableName) == InvalidTableHandle)
			{
				return;
			}
			// C is saved in its own package; A and B are saved with the level. C's package is applied before the tree is built, so the build lists C
			FTreeHarness Harness(MakeWorld({ LevelPath, APath, BPath }));
			FPackageContents External;
			External.PackageName = FName(CPackage);
			External.Entities.AddDefaulted_GetRef().Path = FSoftObjectPath(CPath);
			External.Entities.Last().bExternalPackage = true;
			Harness.Store.ApplyPackage(External);
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			Harness.Build();
			Mirror.Tick();
			const RowHandle ARow = Mirror.FindRow(Harness.Find(APath));
			const RowHandle BRow = Mirror.FindRow(Harness.Find(BPath));
			const RowHandle CRow = Mirror.FindRow(Harness.Find(CPath));

			FString PackageFilePath;
			TestTrue(TEXT("The test package has a file path"), FEntityMetaDataOutlinerMirror::MakePackageFilePath(FName(WorldPackage), /*bInIsMapPackage=*/ false, PackageFilePath));
			const RowHandle PackageRow = Storage->LookupMappedRow(UE::Editor::RevisionControl::MappingDomain, FMapKeyView(PackageFilePath));
			TestTrue(TEXT("The package has a row"), Storage->IsRowAvailable(PackageRow));
			const FTypedElementPackagePathColumn* PathColumn = Storage->GetColumn<FTypedElementPackagePathColumn>(PackageRow);
			if (TestNotNull(TEXT("The package row has a package path"), PathColumn))
			{
				TestEqual(TEXT("The package row has the package's name"), PathColumn->Path, FString(WorldPackage));
			}
			FString CPackageFilePath;
			TestTrue(TEXT("C's package has a file path"), FEntityMetaDataOutlinerMirror::MakePackageFilePath(FName(CPackage), /*bInIsMapPackage=*/ false, CPackageFilePath));
			const RowHandle CPackageRow = Storage->LookupMappedRow(UE::Editor::RevisionControl::MappingDomain, FMapKeyView(CPackageFilePath));
			TestTrue(TEXT("C's package has a row of its own"), Storage->IsRowAvailable(CPackageRow) && CPackageRow != PackageRow);
			const FTypedElementPackagePathColumn* CPathColumn = Storage->GetColumn<FTypedElementPackagePathColumn>(CPackageRow);
			if (TestNotNull(TEXT("C's package row has a package path"), CPathColumn))
			{
				TestEqual(TEXT("C's package row has the package's name"), CPathColumn->Path, FString(CPackage));
			}
			for (const RowHandle Row : { ARow, BRow, CRow })
			{
				const FTypedElementPackageReference* PackageReference = Storage->GetColumn<FTypedElementPackageReference>(Row);
				if (TestNotNull(TEXT("The row has a package reference"), PackageReference))
				{
					TestRow(TEXT("The row references the row of the package it is saved in"), PackageReference->Row, Row == CRow ? CPackageRow : PackageRow);
				}
				TestTrue(TEXT("The row carries the metadata tag"), Storage->HasColumns<FEntityMetaDataTag>(Row));
			}
			TestTrue(TEXT("C is the primary object of its package"), Storage->HasColumns<FTedsPrimaryPackageObjectTag>(CRow));
			TestFalse(TEXT("A is saved with the level"), Storage->HasColumns<FTedsPrimaryPackageObjectTag>(ARow));
			TestRow(TEXT("B is still under A"), GetParentRow(BRow), ARow);
			TestRow(TEXT("A is still under the level row"), GetParentRow(ARow), LevelRow);
			TestRow(TEXT("C is still under the level row"), GetParentRow(CRow), LevelRow);
			const FTypedElementLabelColumn* Label = Storage->GetColumn<FTypedElementLabelColumn>(CRow);
			if (TestNotNull(TEXT("C's row has a label"), Label))
			{
				TestEqual(TEXT("C's label is its name"), Label->Label, FString(TEXT("C")));
			}

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("GivesANewRowItsPackageBeforeAnObserverOfTheReferenceRuns", [this]()
		{
			using namespace UE::Editor::DataStorage;
			using namespace UE::Editor::DataStorage::Queries;
			if (Storage == nullptr || Table == InvalidTableHandle || Storage->FindTable(PackageTableName) == InvalidTableHandle)
			{
				return;
			}
			// Where revision control follows the package of every row (the Lore provider), it starts doing so from an observer of the reference column, which reads the package row at once. The observer here records what such an observer reads
			TMap<RowHandle, RowHandle> PackageRowReadByObserver;
			const QueryHandle Observer = Storage->RegisterQuery(
				Select(
					TEXT("EntityMetaDataOutlinerTest: record the package reference of a new entity metadata row"),
					FObserver::OnAdd<FTypedElementPackageReference>().SetExecutionMode(EExecutionMode::GameThread),
					[&PackageRowReadByObserver](IQueryContext& Context, RowHandle Row, const FTypedElementPackageReference& PackageReference)
					{
						PackageRowReadByObserver.Add(Row, PackageReference.Row);
					})
				.Where()
					.All<FEntityMetaDataTag>()
				.Compile());
			ON_SCOPE_EXIT
			{
				Storage->UnregisterQuery(Observer);
			};

			// C is saved in its own package; A and B are saved with the level
			FTreeHarness Harness(MakeWorld({ LevelPath, APath, BPath }));
			FPackageContents External;
			External.PackageName = FName(CPackage);
			External.Entities.AddDefaulted_GetRef().Path = FSoftObjectPath(CPath);
			External.Entities.Last().bExternalPackage = true;
			Harness.Store.ApplyPackage(External);
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			Harness.Build();
			Mirror.Tick();

			FString PackageFilePath;
			TestTrue(TEXT("The test package has a file path"), FEntityMetaDataOutlinerMirror::MakePackageFilePath(FName(WorldPackage), /*bInIsMapPackage=*/ false, PackageFilePath));
			const RowHandle PackageRow = Storage->LookupMappedRow(UE::Editor::RevisionControl::MappingDomain, FMapKeyView(PackageFilePath));
			TestTrue(TEXT("The package has a row"), Storage->IsRowAvailable(PackageRow));
			FString CPackageFilePath;
			TestTrue(TEXT("C's package has a file path"), FEntityMetaDataOutlinerMirror::MakePackageFilePath(FName(CPackage), /*bInIsMapPackage=*/ false, CPackageFilePath));
			const RowHandle CPackageRow = Storage->LookupMappedRow(UE::Editor::RevisionControl::MappingDomain, FMapKeyView(CPackageFilePath));
			TestTrue(TEXT("C's package has a row of its own"), Storage->IsRowAvailable(CPackageRow) && CPackageRow != PackageRow);

			const RowHandle CRow = Mirror.FindRow(Harness.Find(CPath));
			for (const RowHandle Row : { Mirror.FindRow(Harness.Find(APath)), Mirror.FindRow(Harness.Find(BPath)), CRow })
			{
				const RowHandle* PackageRowRead = PackageRowReadByObserver.Find(Row);
				if (TestNotNull(TEXT("The observer saw the reference of the row"), PackageRowRead))
				{
					TestRow(TEXT("The observer read the row of the package the row is saved in"), *PackageRowRead, Row == CRow ? CPackageRow : PackageRow);
				}
			}

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("FollowsAnEntityMovedToItsOwnPackage", [this]()
		{
			using namespace UE::Editor::DataStorage;
			if (Storage == nullptr || Table == InvalidTableHandle || Storage->FindTable(PackageTableName) == InvalidTableHandle)
			{
				return;
			}
			// C is saved with the level at first
			FTreeHarness Harness(MakeWorld({ LevelPath, APath, CPath }));
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			Harness.Build();
			Mirror.Tick();
			const FResolvedEntityId C = Harness.Find(CPath);
			const RowHandle CRow = Mirror.FindRow(C);
			const FTypedElementPackageReference* ReferenceBefore = Storage->GetColumn<FTypedElementPackageReference>(CRow);
			const RowHandle WorldPackageRow = ReferenceBefore != nullptr ? ReferenceBefore->Row : InvalidRowHandle;
			TestTrue(TEXT("C references the level's package at first"), Storage->IsRowAvailable(WorldPackageRow));

			// C's own package is saved: it takes C over from the level's package
			FPackageContents External;
			External.PackageName = FName(CPackage);
			External.Entities.AddDefaulted_GetRef().Path = FSoftObjectPath(CPath);
			External.Entities.Last().bExternalPackage = true;
			Harness.Apply(External);
			Mirror.Tick();

			TestTrue(TEXT("C's node keeps its handle"), Harness.Tree.IsValid(C) && Harness.Find(CPath) == C);
			TestRow(TEXT("C keeps its row"), Mirror.FindRow(C), CRow);
			FString CPackageFilePath;
			TestTrue(TEXT("C's package has a file path"), FEntityMetaDataOutlinerMirror::MakePackageFilePath(FName(CPackage), /*bInIsMapPackage=*/ false, CPackageFilePath));
			const RowHandle CPackageRow = Storage->LookupMappedRow(UE::Editor::RevisionControl::MappingDomain, FMapKeyView(CPackageFilePath));
			TestTrue(TEXT("C's package has a row"), Storage->IsRowAvailable(CPackageRow) && CPackageRow != WorldPackageRow);
			const FTypedElementPackageReference* ReferenceAfter = Storage->GetColumn<FTypedElementPackageReference>(CRow);
			if (TestNotNull(TEXT("C still has a package reference"), ReferenceAfter))
			{
				TestRow(TEXT("C references its own package"), ReferenceAfter->Row, CPackageRow);
			}
			TestTrue(TEXT("C is the primary object of its package"), Storage->HasColumns<FTedsPrimaryPackageObjectTag>(CRow));

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("FollowsThePackageOfTheNodeAboveAChildThatHasNoRecord", [this]()
		{
			using namespace UE::Editor::DataStorage;
			USceneGraphEditorSubsystem* Subsystem = UE::SceneGraphEditorSubsystem::Tests::GetSubsystem();
			UEntityClassMetaData* ClassMetaData = UEntityClassMetaData::Get();
			if (Storage == nullptr || Table == InvalidTableHandle || Storage->FindTable(PackageTableName) == InvalidTableHandle || Subsystem == nullptr || ClassMetaData == nullptr)
			{
				return;
			}

			// Declared first, so that the provider comes back once the prefab's files are deleted: the prefab is made and saved without being marked for add
			const UE::EntityMetaData::Tests::FScopedSourceControlOff SourceControlOff;

			// A prefab whose template has one child. It is saved below: the metadata of a prefab class is read from its package file
			UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors RaisedErrors;
			FSceneGraphPrefabInfo PrefabInfo;
			RaisedErrors.CaptureErrorsIn([Subsystem, &PrefabInfo]()
			{
				PrefabInfo = Subsystem->CreatePrefab(TEXT("EntityMetaDataOutlinerTest"), FString::Printf(TEXT("EntityMetaDataOutlinerTest_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
				if (PrefabInfo.Prefab != nullptr && PrefabInfo.RootEntity != nullptr)
				{
					Subsystem->CreateEntity(verse::entity::StaticClass(), FTransform::Identity, TEXT("TemplateChild"), PrefabInfo.RootEntity);
					Subsystem->ApplyPrefabEdits(PrefabInfo.Prefab);
				}
			});
			UEntityPrefab* PrefabAsset = PrefabInfo.Prefab;
			TArray<FString> SavedFiles;
			ON_SCOPE_EXIT
			{
				// The files go, then what keeps the asset in memory, and the class metadata forgets what it read from the files
				for (const FString& SavedFile : SavedFiles)
				{
					IFileManager::Get().Delete(*SavedFile);
				}
				if (PrefabAsset != nullptr)
				{
					PrefabAsset->ClearFlags(RF_Public | RF_Standalone);
					PrefabAsset->GetPackage()->SetDirtyFlag(false);
					ClassMetaData->InvalidatePackage(PrefabAsset->GetPackage()->GetFName());
				}
			};
			TestEqual(TEXT("Making the prefab raised no error"), RaisedErrors.GetErrors(), FString());
			if (!TestNotNull(TEXT("The prefab was made"), PrefabAsset))
			{
				return;
			}
			UPackage* PrefabPackage = PrefabAsset->GetPackage();
			TArray<UPackage*> PrefabPackages = { PrefabPackage };
			bool bSaved = UEditorLoadingAndSavingUtils::SavePackages(PrefabPackages, /*bOnlyDirty=*/ false);
			// Listed after the save, which compiles the prefab again: the template entities saved in packages of their own
			const TArray<UPackage*> ExternalPackages = PrefabPackage->GetExternalPackages();
			if (bSaved && !ExternalPackages.IsEmpty())
			{
				bSaved = UEditorLoadingAndSavingUtils::SavePackages(ExternalPackages, /*bOnlyDirty=*/ false);
			}
			PrefabPackages.Append(ExternalPackages);
			for (const UPackage* SavedPackage : PrefabPackages)
			{
				FString SavedFile;
				if (FPackageName::TryConvertLongPackageNameToFilename(SavedPackage->GetName(), SavedFile, FPackageName::GetAssetPackageExtension()))
				{
					SavedFiles.Add(SavedFile);
				}
			}
			ClassMetaData->InvalidatePackage(PrefabPackage->GetFName());
			if (!TestTrue(TEXT("The prefab was saved"), bSaved) || !TestNotNull(TEXT("The prefab has a class"), PrefabAsset->GeneratedClass.Get()))
			{
				return;
			}

			// C is an instance of the prefab, saved with the level at first. Its child comes from the prefab only: no package has a record of it
			FPackageContents World = MakeWorld({ LevelPath, CPath });
			World.Entities.Last().ClassPath = FTopLevelAssetPath(PrefabAsset->GeneratedClass.Get());
			FTreeHarness Harness(World, ClassMetaData);
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			Harness.Build();
			Mirror.Tick();
			const FResolvedEntityId C = Harness.Find(CPath);
			FResolvedEntityId Child;
			Harness.Tree.ForEachInSubtree(C, [&Harness, &Child, C](FResolvedEntityId Descendant)
			{
				if (!(Descendant == C) && !Harness.Tree.HasStoreEntity(Descendant))
				{
					Child = Descendant;
				}
			});
			const RowHandle CRow = Mirror.FindRow(C);
			const RowHandle ChildRow = Child.IsSet() ? Mirror.FindRow(Child) : InvalidRowHandle;
			if (TestTrue(TEXT("C has a child that comes from its prefab only, and the child has a row"), Storage->IsRowAvailable(CRow) && Storage->IsRowAvailable(ChildRow)))
			{
				const FTypedElementPackageReference* CReferenceBefore = Storage->GetColumn<FTypedElementPackageReference>(CRow);
				const RowHandle WorldPackageRow = CReferenceBefore != nullptr ? CReferenceBefore->Row : InvalidRowHandle;
				TestTrue(TEXT("C references the level's package at first"), Storage->IsRowAvailable(WorldPackageRow));
				const FTypedElementPackageReference* ChildReferenceBefore = Storage->GetColumn<FTypedElementPackageReference>(ChildRow);
				if (TestNotNull(TEXT("The child has a package reference"), ChildReferenceBefore))
				{
					TestRow(TEXT("The child references the package C is saved in"), ChildReferenceBefore->Row, WorldPackageRow);
				}

				// C's own package is saved: it takes C over from the level's package. The tree reports the change for C only
				FPackageContents External;
				External.PackageName = FName(CPackage);
				External.Entities.AddDefaulted_GetRef().Path = FSoftObjectPath(CPath);
				External.Entities.Last().ClassPath = FTopLevelAssetPath(PrefabAsset->GeneratedClass.Get());
				External.Entities.Last().bExternalPackage = true;
				Harness.Apply(External);
				Mirror.Tick();

				TestTrue(TEXT("The child's node keeps its handle"), Harness.Tree.IsValid(Child));
				TestRow(TEXT("The child keeps its row"), Mirror.FindRow(Child), ChildRow);
				FString CPackageFilePath;
				TestTrue(TEXT("C's package has a file path"), FEntityMetaDataOutlinerMirror::MakePackageFilePath(FName(CPackage), /*bInIsMapPackage=*/ false, CPackageFilePath));
				const RowHandle CPackageRow = Storage->LookupMappedRow(UE::Editor::RevisionControl::MappingDomain, FMapKeyView(CPackageFilePath));
				TestTrue(TEXT("C's package has a row"), Storage->IsRowAvailable(CPackageRow) && CPackageRow != WorldPackageRow);
				const FTypedElementPackageReference* ChildReferenceAfter = Storage->GetColumn<FTypedElementPackageReference>(ChildRow);
				if (TestNotNull(TEXT("The child still has a package reference"), ChildReferenceAfter))
				{
					TestRow(TEXT("The child references C's own package"), ChildReferenceAfter->Row, CPackageRow);
				}
				TestFalse(TEXT("The child is not the primary object of C's package"), Storage->HasColumns<FTedsPrimaryPackageObjectTag>(ChildRow));
			}

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("ReadsTheClassAgainOnceItsPackageIsLoaded", [this]()
		{
			if (Storage == nullptr || Table == InvalidTableHandle)
			{
				return;
			}
			// A's class is not in memory; B has no class
			FPackageContents World = MakeWorld({ LevelPath, APath, BPath });
			World.Entities[1].ClassPath = FTopLevelAssetPath(LateClassPath);
			FTreeHarness Harness(World);
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			const UClass* LateClass = nullptr;
			FEntityMetaDataOutlinerMirrorTestAccess::SetClassResolver(Mirror, [&LateClass](const FTopLevelAssetPath& InClassPath)
			{
				return InClassPath == FTopLevelAssetPath(LateClassPath) ? LateClass : nullptr;
			});
			Harness.Build();
			Mirror.Tick();
			const RowHandle ARow = Mirror.FindRow(Harness.Find(APath));
			const RowHandle BRow = Mirror.FindRow(Harness.Find(BPath));

			auto GetRowClass = [this](RowHandle InRow) -> const UStruct*
			{
				const FTypedElementClassTypeInfoColumn* TypeInfo = Storage->GetColumn<FTypedElementClassTypeInfoColumn>(InRow);
				return TypeInfo != nullptr ? TypeInfo->TypeInfo.Get() : nullptr;
			};
			TestTrue(TEXT("A's row has the entity base class while its class is not in memory"), GetRowClass(ARow) == verse::entity::StaticClass());
			TestFalse(TEXT("Nothing is queued after the pass"), Mirror.HasQueuedChanges());

			// Another package changes nothing
			Mirror.OnPackageLoaded(FName(WorldPackage));
			TestFalse(TEXT("A package no row waits for queues nothing"), Mirror.HasQueuedChanges());

			// The package of A's class is loaded
			LateClass = UObject::StaticClass();
			Mirror.OnPackageLoaded(FName(LateClassPackage));
			TestTrue(TEXT("The load of the class's package queues A"), Mirror.HasQueuedChanges());
			TestTrue(TEXT("No row changes before the pass"), GetRowClass(ARow) == verse::entity::StaticClass());
			Mirror.Tick();
			TestTrue(TEXT("A's row has its class after the pass"), GetRowClass(ARow) == LateClass);
			TestTrue(TEXT("B's row, which has no class, still has the entity base class"), GetRowClass(BRow) == verse::entity::StaticClass());
			TestRow(TEXT("A kept its row"), Mirror.FindRow(Harness.Find(APath)), ARow);
			TestRow(TEXT("A is still under the level row"), GetParentRow(ARow), LevelRow);
			TestRow(TEXT("B is still under A"), GetParentRow(BRow), ARow);

			// A no longer waits
			Mirror.OnPackageLoaded(FName(LateClassPackage));
			TestFalse(TEXT("A second load of the package queues nothing"), Mirror.HasQueuedChanges());

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("MovesTheRowsUnderTheLevelEntityRowThatComesLater", [this]()
		{
			if (Storage == nullptr || Table == InvalidTableHandle)
			{
				return;
			}
			FTreeHarness Harness(MakeWorld({ LevelPath, APath }));
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Harness.Build();

			// The level entity has no row yet: the rows are created all the same
			Mirror.Tick();
			const RowHandle RootRow = Mirror.FindRow(Harness.Find(LevelPath));
			const RowHandle ARow = Mirror.FindRow(Harness.Find(APath));
			TestEqual(TEXT("One row per node"), Mirror.NumRows(), 2);
			TestTrue(TEXT("The row of the level entity's node is hidden while the level entity has no row"), IsHidden(RootRow));
			TestFalse(TEXT("A's row is shown"), IsHidden(ARow));
			TestRow(TEXT("A is under the row of the level entity's node"), GetParentRow(ARow), RootRow);
			TestFalse(TEXT("Nothing is left queued"), Mirror.HasQueuedChanges());

			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			TestFalse(TEXT("No refresh: no row was shown or hidden"), Mirror.Tick());
			TestRow(TEXT("A moves under the level row"), GetParentRow(ARow), LevelRow);
			TestTrue(TEXT("The row of the level entity's node stays hidden"), IsHidden(RootRow));
			TestFalse(TEXT("A's row is still shown"), IsHidden(ARow));

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("FollowsRenamesWithoutLeakingRows", [this]()
		{
			if (Storage == nullptr || Table == InvalidTableHandle)
			{
				return;
			}
			FTreeHarness Harness(MakeWorld({ LevelPath, APath, BPath }));
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			Harness.Build();
			Mirror.Tick();
			const RowHandle ARow = Mirror.FindRow(Harness.Find(APath));
			const RowHandle OldBRow = Mirror.FindRow(Harness.Find(BPath));

			// B saved as B2: the tree removes B and adds B2
			Harness.Apply(MakeWorld({ LevelPath, APath, B2Path }));
			Mirror.Tick();

			const RowHandle B2Row = Mirror.FindRow(Harness.Find(B2Path));
			TestEqual(TEXT("Still one row per node"), Mirror.NumRows(), 3);
			TestFalse(TEXT("B's row is removed"), Storage->IsRowAvailable(OldBRow));
			TestTrue(TEXT("B2 has a row"), Storage->IsRowAvailable(B2Row));
			TestRow(TEXT("B2 is under A"), GetParentRow(B2Row), ARow);
			TestRow(TEXT("A kept its row"), Mirror.FindRow(Harness.Find(APath)), ARow);

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("RemovesEveryRowWhenDetached", [this]()
		{
			if (Storage == nullptr || Table == InvalidTableHandle)
			{
				return;
			}
			FTreeHarness Harness(MakeWorld({ LevelPath, APath, BPath, CPath }));
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			Harness.Build();
			Mirror.Tick();
			const TArray<RowHandle> Rows = { Mirror.FindRow(Harness.Find(APath)), Mirror.FindRow(Harness.Find(BPath)), Mirror.FindRow(Harness.Find(CPath)) };

			Mirror.Detach(/*bRemoveRows=*/ true);

			TestEqual(TEXT("No row left in the mirror"), Mirror.NumRows(), 0);
			TestNull(TEXT("No tree left in the mirror"), Mirror.GetTree());
			for (const RowHandle Row : Rows)
			{
				TestFalse(TEXT("The row is removed"), Storage->IsRowAvailable(Row));
			}
			TestTrue(TEXT("The level row is not the mirror's"), Storage->IsRowAvailable(LevelRow));
		});

		It("HidesTheRowOfAnEntityLoadedAfterItsNode", [this]()
		{
			if (Storage == nullptr || Table == InvalidTableHandle)
			{
				return;
			}
			FTreeHarness Harness(MakeWorld({ LevelPath, APath, BPath }));
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			Harness.Build();
			Mirror.Tick();
			const RowHandle ARow = Mirror.FindRow(Harness.Find(APath));
			const RowHandle BRow = Mirror.FindRow(Harness.Find(BPath));

			const RowHandle AEntityRow = AddEntityRow();
			Mirror.OnEntityRowAdded(AEntityRow, FSoftObjectPath(APath));
			TestFalse(TEXT("No row changes before the pass"), IsHidden(ARow));
			TestTrue(TEXT("The outliners are refreshed for the row hidden"), Mirror.Tick());

			TestTrue(TEXT("A's row is hidden"), IsHidden(ARow));
			TestFalse(TEXT("B's row is still shown"), IsHidden(BRow));
			TestRow(TEXT("B moves under A's entity row"), GetParentRow(BRow), AEntityRow);
			TestFalse(TEXT("A's entity row is linked"), Mirror.IsEntityRowUnlinked(AEntityRow));
			if (const FEntityMetaDataNodeColumn* NodeColumn = GetNodeColumn(ARow))
			{
				TestRow(TEXT("A's row points at A's entity row"), NodeColumn->LoadedEntityRow, AEntityRow);
			}

			// A and B leave the saved state, then come back: the entity row waits, then takes the new row
			Harness.Apply(MakeWorld({ LevelPath }));
			Mirror.Tick();
			TestEqual(TEXT("A's and B's rows are removed"), Mirror.NumRows(), 1);
			TestTrue(TEXT("A's entity row waits for a node"), Mirror.IsEntityRowUnlinked(AEntityRow));

			Harness.Apply(MakeWorld({ LevelPath, APath, BPath }));
			Mirror.Tick();
			const RowHandle NewARow = Mirror.FindRow(Harness.Find(APath));
			const RowHandle NewBRow = Mirror.FindRow(Harness.Find(BPath));
			TestTrue(TEXT("A's new row is hidden"), IsHidden(NewARow));
			TestRow(TEXT("B's new row is under A's entity row"), GetParentRow(NewBRow), AEntityRow);
			TestFalse(TEXT("A's entity row is linked again"), Mirror.IsEntityRowUnlinked(AEntityRow));

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("HidesTheRowOfAnEntityLoadedBeforeItsNode", [this]()
		{
			if (Storage == nullptr || Table == InvalidTableHandle)
			{
				return;
			}
			FTreeHarness Harness(MakeWorld({ LevelPath, APath, BPath }));
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));

			const RowHandle AEntityRow = AddEntityRow();
			Mirror.OnEntityRowAdded(AEntityRow, FSoftObjectPath(APath));
			TestTrue(TEXT("A's entity row waits for its node's row"), Mirror.IsEntityRowUnlinked(AEntityRow));

			Harness.Build();
			Mirror.Tick();
			const RowHandle ARow = Mirror.FindRow(Harness.Find(APath));
			const RowHandle BRow = Mirror.FindRow(Harness.Find(BPath));
			TestTrue(TEXT("A's row is created hidden"), IsHidden(ARow));
			TestFalse(TEXT("B's row is shown"), IsHidden(BRow));
			TestRow(TEXT("B is under A's entity row"), GetParentRow(BRow), AEntityRow);
			TestFalse(TEXT("A's entity row is linked"), Mirror.IsEntityRowUnlinked(AEntityRow));

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("DoesNotRelinkARowHeldByALiveEntityRow", [this]()
		{
			if (Storage == nullptr || Table == InvalidTableHandle)
			{
				return;
			}
			FTreeHarness Harness(MakeWorld({ LevelPath, APath }));
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			Harness.Build();
			Mirror.Tick();
			const RowHandle ARow = Mirror.FindRow(Harness.Find(APath));

			const RowHandle FirstEntityRow = AddEntityRow();
			const RowHandle SecondEntityRow = AddEntityRow();
			Mirror.OnEntityRowAdded(FirstEntityRow, FSoftObjectPath(APath));
			Mirror.OnEntityRowAdded(SecondEntityRow, FSoftObjectPath(APath));
			Mirror.Tick();

			if (const FEntityMetaDataNodeColumn* NodeColumn = GetNodeColumn(ARow))
			{
				TestRow(TEXT("A's row keeps its first entity row"), NodeColumn->LoadedEntityRow, FirstEntityRow);
			}
			TestTrue(TEXT("The second entity row waits"), Mirror.IsEntityRowUnlinked(SecondEntityRow));

			// The first entity row goes: the second one, added before that, takes the row
			RemoveEntityRow(FirstEntityRow);
			Mirror.OnEntityRowRemoved(FirstEntityRow);
			TestFalse(TEXT("No refresh: A's row stays hidden"), Mirror.Tick());
			if (const FEntityMetaDataNodeColumn* NodeColumn = GetNodeColumn(ARow))
			{
				TestRow(TEXT("A's row takes the second entity row"), NodeColumn->LoadedEntityRow, SecondEntityRow);
			}
			TestTrue(TEXT("A's row is hidden"), IsHidden(ARow));
			TestFalse(TEXT("The second entity row is linked"), Mirror.IsEntityRowUnlinked(SecondEntityRow));

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("LinksAReservedEntityRowOnceItIsAssigned", [this]()
		{
			if (Storage == nullptr || Table == InvalidTableHandle)
			{
				return;
			}
			FTreeHarness Harness(MakeWorld({ LevelPath, APath }));
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			Harness.Build();
			Mirror.Tick();
			const RowHandle ARow = Mirror.FindRow(Harness.Find(APath));

			// The row of A's entity is reserved, and assigned only later
			RowHandle AEntityRow = InvalidRowHandle;
			Storage->BatchReserveRows(MakeArrayView(&AEntityRow, 1));
			Mirror.OnEntityRowAdded(AEntityRow, FSoftObjectPath(APath));
			Mirror.Tick();
			TestTrue(TEXT("A's entity row waits while it is only reserved"), Mirror.IsEntityRowUnlinked(AEntityRow));
			TestFalse(TEXT("A's row is shown"), IsHidden(ARow));

			// Nothing else is queued when the row is assigned: the mirror still tries it
			Storage->AddRow(AEntityRow, EntityStandInTable);
			TestRows.Add(AEntityRow);
			Mirror.Tick();
			TestFalse(TEXT("A's entity row is linked"), Mirror.IsEntityRowUnlinked(AEntityRow));
			TestTrue(TEXT("A's row is hidden"), IsHidden(ARow));
			if (const FEntityMetaDataNodeColumn* NodeColumn = GetNodeColumn(ARow))
			{
				TestRow(TEXT("A's row is linked to A's entity row"), NodeColumn->LoadedEntityRow, AEntityRow);
			}
			TestFalse(TEXT("Nothing is left queued"), Mirror.HasQueuedChanges());

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("ShowsTheRowAgainWhenItsEntityRowGoes", [this]()
		{
			if (Storage == nullptr || Table == InvalidTableHandle)
			{
				return;
			}
			FTreeHarness Harness(MakeWorld({ LevelPath, APath, BPath }));
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			Harness.Build();
			Mirror.Tick();
			const RowHandle ARow = Mirror.FindRow(Harness.Find(APath));
			const RowHandle BRow = Mirror.FindRow(Harness.Find(BPath));

			const RowHandle AEntityRow = AddEntityRow();
			Mirror.OnEntityRowAdded(AEntityRow, FSoftObjectPath(APath));
			Mirror.Tick();
			TestRow(TEXT("B moves under A's entity row"), GetParentRow(BRow), AEntityRow);

			// A's entity is unloaded: its row goes, which leaves B's row with no parent
			RemoveEntityRow(AEntityRow);
			Mirror.OnEntityRowRemoved(AEntityRow);
			TestTrue(TEXT("The entity row waits for the next pass"), Mirror.HasQueuedChanges());
			TestTrue(TEXT("The outliners are refreshed for the row shown again"), Mirror.Tick());

			TestFalse(TEXT("A's row is shown again"), IsHidden(ARow));
			TestRow(TEXT("B is back under A's row"), GetParentRow(BRow), ARow);
			TestRow(TEXT("A is still under the level row"), GetParentRow(ARow), LevelRow);
			TestFalse(TEXT("Nothing is left queued"), Mirror.HasQueuedChanges());
			if (const FEntityMetaDataNodeColumn* NodeColumn = GetNodeColumn(ARow))
			{
				TestRow(TEXT("A's row has no entity row"), NodeColumn->LoadedEntityRow, InvalidRowHandle);
			}

			// The entity comes back
			const RowHandle NewAEntityRow = AddEntityRow();
			Mirror.OnEntityRowAdded(NewAEntityRow, FSoftObjectPath(APath));
			Mirror.Tick();
			TestTrue(TEXT("A's row is hidden again"), IsHidden(ARow));
			TestRow(TEXT("B moves under A's new entity row"), GetParentRow(BRow), NewAEntityRow);

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("TellsADeletedEntityFromAnUnloadedOneByItsObject", [this]()
		{
			if (Storage == nullptr || Table == InvalidTableHandle)
			{
				return;
			}
			FTreeHarness Harness(MakeWorld({ LevelPath, APath, BPath }));
			// No deleted entity resolver is set: the mirror looks at the object of the loaded entity row
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			Harness.Build();
			Mirror.Tick();
			const RowHandle ARow = Mirror.FindRow(Harness.Find(APath));
			const RowHandle BRow = Mirror.FindRow(Harness.Find(BPath));

			// The objects standing in for A are at A's path, as the mirror links an entity row at the path of its object. They are moved out of that path when the test is done with them
			const auto MoveOutOfItsPath = [](UObject& InObject)
			{
				InObject.Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
			};
			UPackage* const TestPackage = CreatePackage(WorldPackage);
			TestPackage->SetFlags(RF_Transient);
			UObject* AParent = TestPackage;
			for (const TCHAR* Name : { TEXT("EntityMetaDataOutlinerTest"), TEXT("PersistentLevel"), TEXT("LevelEntity") })
			{
				AParent = NewObject<UObjectRedirector>(AParent, FName(Name), RF_Transient);
			}
			const TStrongObjectPtr<UObject> AParentKeptAlive(AParent);
			ON_SCOPE_EXIT
			{
				MoveOutOfItsPath(*AParent->GetOutermostObject());
			};

			// The row of a loaded entity whose object is alive goes away: the entity was unloaded
			const TStrongObjectPtr<UObject> UnloadedEntity(NewObject<UObjectRedirector>(AParent, FName(TEXT("A")), RF_Transient));
			TestEqual(TEXT("The object standing in for A is at A's path"), FSoftObjectPath(UnloadedEntity.Get()).ToString(), FString(APath));
			const RowHandle UnloadedEntityRow = AddEntityRow();
			Storage->AddColumns<FTypedElementUObjectColumn>(UnloadedEntityRow);
			Storage->GetColumn<FTypedElementUObjectColumn>(UnloadedEntityRow)->Object = UnloadedEntity.Get();
			Mirror.OnEntityRowAdded(UnloadedEntityRow, FSoftObjectPath(APath));
			Mirror.Tick();
			TestTrue(TEXT("A's row is hidden while A is loaded"), IsHidden(ARow));
			RemoveEntityRow(UnloadedEntityRow);
			Mirror.OnEntityRowRemoved(UnloadedEntityRow);
			Mirror.Tick();
			TestFalse(TEXT("Unloaded: A's row is shown again"), IsHidden(ARow));
			TestFalse(TEXT("Unloaded: B's row is shown"), IsHidden(BRow));
			MoveOutOfItsPath(*UnloadedEntity);

			// The row of a loaded entity whose object is in memory and marked as garbage goes away: the entity was deleted
			const TStrongObjectPtr<UObject> DeletedEntity(NewObject<UObjectRedirector>(AParent, FName(TEXT("A")), RF_Transient));
			const RowHandle DeletedEntityRow = AddEntityRow();
			Storage->AddColumns<FTypedElementUObjectColumn>(DeletedEntityRow);
			Storage->GetColumn<FTypedElementUObjectColumn>(DeletedEntityRow)->Object = DeletedEntity.Get();
			Mirror.OnEntityRowAdded(DeletedEntityRow, FSoftObjectPath(APath));
			Mirror.Tick();
			TestTrue(TEXT("A's row is hidden while A is loaded again"), IsHidden(ARow));
			DeletedEntity->MarkAsGarbage();
			RemoveEntityRow(DeletedEntityRow);
			Mirror.OnEntityRowRemoved(DeletedEntityRow);
			Mirror.Tick();
			TestTrue(TEXT("Deleted: A's row stays hidden"), IsHidden(ARow));
			TestTrue(TEXT("Deleted: B's row is hidden"), IsHidden(BRow));

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("KeepsTheRowOfADeletedEntityHiddenUntilItComesBack", [this]()
		{
			if (Storage == nullptr || Table == InvalidTableHandle)
			{
				return;
			}
			FTreeHarness Harness(MakeWorld({ LevelPath, APath, BPath, DPath, CPath }));
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			FEntityMetaDataOutlinerMirrorTestAccess::SetDeletedEntityResolver(Mirror, MakeDeletedEntityResolver());
			Harness.Build();
			Mirror.Tick();
			const RowHandle ARow = Mirror.FindRow(Harness.Find(APath));
			const RowHandle BRow = Mirror.FindRow(Harness.Find(BPath));
			const RowHandle DRow = Mirror.FindRow(Harness.Find(DPath));
			const RowHandle CRow = Mirror.FindRow(Harness.Find(CPath));

			const RowHandle AEntityRow = AddEntityRow();
			Mirror.OnEntityRowAdded(AEntityRow, FSoftObjectPath(APath));
			Mirror.Tick();

			// A's entity is deleted: A is not shown as unloaded, and neither are the entities under it
			DeleteEntity(Mirror, AEntityRow);
			TestTrue(TEXT("The outliners are refreshed for the rows hidden under A"), Mirror.Tick());
			TestTrue(TEXT("A's row stays hidden"), IsHidden(ARow));
			TestTrue(TEXT("B's row is hidden"), IsHidden(BRow));
			TestTrue(TEXT("D's row is hidden"), IsHidden(DRow));
			TestFalse(TEXT("C's row is still shown"), IsHidden(CRow));
			TestRow(TEXT("B is back under A's row"), GetParentRow(BRow), ARow);
			if (const FEntityMetaDataNodeColumn* NodeColumn = GetNodeColumn(ARow))
			{
				TestRow(TEXT("A's row has no entity row"), NodeColumn->LoadedEntityRow, InvalidRowHandle);
			}
			TestFalse(TEXT("Nothing is left queued"), Mirror.HasQueuedChanges());

			// The deletion is undone: the entity comes back with a new row
			const RowHandle NewAEntityRow = AddEntityRow();
			Mirror.OnEntityRowAdded(NewAEntityRow, FSoftObjectPath(APath));
			TestTrue(TEXT("The outliners are refreshed for the rows shown again"), Mirror.Tick());
			TestTrue(TEXT("A's row is still hidden"), IsHidden(ARow));
			TestFalse(TEXT("B's row is shown again"), IsHidden(BRow));
			TestFalse(TEXT("D's row is shown again"), IsHidden(DRow));
			TestRow(TEXT("B moves under A's new entity row"), GetParentRow(BRow), NewAEntityRow);
			TestFalse(TEXT("Nothing is left queued after the refresh"), Mirror.HasQueuedChanges());

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("HidesTheRowsUnderALoadedEntityThatIsHidden", [this]()
		{
			if (Storage == nullptr || Table == InvalidTableHandle)
			{
				return;
			}
			FTreeHarness Harness(MakeWorld({ LevelPath, APath, BPath, DPath, CPath }));
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			Harness.Build();
			Mirror.Tick();
			const RowHandle ARow = Mirror.FindRow(Harness.Find(APath));
			const RowHandle BRow = Mirror.FindRow(Harness.Find(BPath));
			const RowHandle DRow = Mirror.FindRow(Harness.Find(DPath));
			const RowHandle CRow = Mirror.FindRow(Harness.Find(CPath));

			const RowHandle AEntityRow = AddEntityRow();
			Mirror.OnEntityRowAdded(AEntityRow, FSoftObjectPath(APath));
			Mirror.Tick();

			// An editor mode hides A: the entities under it that are not loaded are hidden with it
			SetEntityRowHidden(Mirror, AEntityRow, /*bInHide=*/ true);
			TestTrue(TEXT("The change waits for the next pass"), Mirror.HasQueuedChanges());
			TestFalse(TEXT("No row changes before the pass"), IsHidden(BRow));
			TestTrue(TEXT("The outliners are refreshed for the rows hidden under A"), Mirror.Tick());
			TestTrue(TEXT("B's row is hidden"), IsHidden(BRow));
			TestTrue(TEXT("D's row is hidden"), IsHidden(DRow));
			TestFalse(TEXT("C's row is still shown"), IsHidden(CRow));

			// B is loaded, then unloaded, while A is hidden: its row is not shown again
			const RowHandle BEntityRow = AddEntityRow();
			Mirror.OnEntityRowAdded(BEntityRow, FSoftObjectPath(BPath));
			Mirror.Tick();
			RemoveEntityRow(BEntityRow);
			Mirror.OnEntityRowRemoved(BEntityRow);
			TestFalse(TEXT("No refresh: B's row stays hidden"), Mirror.Tick());
			TestTrue(TEXT("B's row stays hidden once B is unloaded"), IsHidden(BRow));
			TestTrue(TEXT("D's row stays hidden"), IsHidden(DRow));
			TestRow(TEXT("D is back under B's row"), GetParentRow(DRow), BRow);

			// The editor mode shows A again
			SetEntityRowHidden(Mirror, AEntityRow, /*bInHide=*/ false);
			TestTrue(TEXT("The outliners are refreshed for the rows shown again"), Mirror.Tick());
			TestTrue(TEXT("A's row is still hidden by its entity row"), IsHidden(ARow));
			TestFalse(TEXT("B's row is shown again"), IsHidden(BRow));
			TestFalse(TEXT("D's row is shown again"), IsHidden(DRow));
			TestFalse(TEXT("Nothing is left queued"), Mirror.HasQueuedChanges());

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("HidesTheRowsUnderAnEntityThatIsHiddenBeforeItIsLinked", [this]()
		{
			if (Storage == nullptr || Table == InvalidTableHandle)
			{
				return;
			}
			FTreeHarness Harness(MakeWorld({ LevelPath, APath, BPath, CPath }));
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));

			// A is hidden before the mirror has a row for its node: the mirror is not told, as the row is not linked
			const RowHandle AEntityRow = AddEntityRow();
			Mirror.OnEntityRowAdded(AEntityRow, FSoftObjectPath(APath));
			SetEntityRowHidden(Mirror, AEntityRow, /*bInHide=*/ true);

			Harness.Build();
			Mirror.Tick();
			const RowHandle BRow = Mirror.FindRow(Harness.Find(BPath));
			const RowHandle CRow = Mirror.FindRow(Harness.Find(CPath));
			TestTrue(TEXT("B's row is hidden under the hidden A"), IsHidden(BRow));
			TestFalse(TEXT("C's row is shown"), IsHidden(CRow));

			// A goes away while hidden: B is shown as an entity that is not loaded
			RemoveEntityRow(AEntityRow);
			Mirror.OnEntityRowRemoved(AEntityRow);
			Mirror.OnEntityRowHiddenChanged(AEntityRow);
			TestTrue(TEXT("The outliners are refreshed for the rows shown again"), Mirror.Tick());
			TestFalse(TEXT("B's row is shown again"), IsHidden(BRow));
			TestFalse(TEXT("Nothing is left queued"), Mirror.HasQueuedChanges());

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("RemovesTheRowOfADeletedEntityWhenItsNodeGoes", [this]()
		{
			if (Storage == nullptr || Table == InvalidTableHandle)
			{
				return;
			}
			FTreeHarness Harness(MakeWorld({ LevelPath, APath, BPath }));
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			FEntityMetaDataOutlinerMirrorTestAccess::SetDeletedEntityResolver(Mirror, MakeDeletedEntityResolver());
			Harness.Build();
			Mirror.Tick();
			const RowHandle ARow = Mirror.FindRow(Harness.Find(APath));
			const RowHandle BRow = Mirror.FindRow(Harness.Find(BPath));

			const RowHandle AEntityRow = AddEntityRow();
			Mirror.OnEntityRowAdded(AEntityRow, FSoftObjectPath(APath));
			Mirror.Tick();
			DeleteEntity(Mirror, AEntityRow);
			Mirror.Tick();
			TestTrue(TEXT("A's row stays hidden"), IsHidden(ARow));
			TestTrue(TEXT("B's row is hidden"), IsHidden(BRow));

			// The deletion is saved: the nodes go
			Harness.Apply(MakeWorld({ LevelPath }));
			Mirror.Tick();
			TestEqual(TEXT("Only the row of the level entity's node is left"), Mirror.NumRows(), 1);
			TestFalse(TEXT("A's row is removed"), Storage->IsRowAvailable(ARow));
			TestFalse(TEXT("B's row is removed"), Storage->IsRowAvailable(BRow));

			// An entity saved at the same path later is a new unloaded entity
			Harness.Apply(MakeWorld({ LevelPath, APath }));
			Mirror.Tick();
			const RowHandle NewARow = Mirror.FindRow(Harness.Find(APath));
			TestTrue(TEXT("A has a new row"), Storage->IsRowAvailable(NewARow));
			TestFalse(TEXT("A's new row is shown"), IsHidden(NewARow));

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("ShowsTheRowsUnderDeletedEntitiesOnceEveryOneIsBack", [this]()
		{
			if (Storage == nullptr || Table == InvalidTableHandle)
			{
				return;
			}
			FTreeHarness Harness(MakeWorld({ LevelPath, APath, BPath, DPath }));
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			FEntityMetaDataOutlinerMirrorTestAccess::SetDeletedEntityResolver(Mirror, MakeDeletedEntityResolver());
			Harness.Build();
			Mirror.Tick();
			const RowHandle ARow = Mirror.FindRow(Harness.Find(APath));
			const RowHandle BRow = Mirror.FindRow(Harness.Find(BPath));
			const RowHandle DRow = Mirror.FindRow(Harness.Find(DPath));

			// A and B are loaded, D is not; deleting A deletes B with it
			const RowHandle AEntityRow = AddEntityRow();
			const RowHandle BEntityRow = AddEntityRow();
			Mirror.OnEntityRowAdded(AEntityRow, FSoftObjectPath(APath));
			Mirror.OnEntityRowAdded(BEntityRow, FSoftObjectPath(BPath));
			Mirror.Tick();
			DeleteEntity(Mirror, AEntityRow);
			DeleteEntity(Mirror, BEntityRow);
			Mirror.Tick();
			TestTrue(TEXT("A's row stays hidden"), IsHidden(ARow));
			TestTrue(TEXT("B's row stays hidden"), IsHidden(BRow));
			TestTrue(TEXT("D's row is hidden"), IsHidden(DRow));

			// The deletion is undone, B's row first: D waits for A, which is above it and still deleted
			const RowHandle NewBEntityRow = AddEntityRow();
			Mirror.OnEntityRowAdded(NewBEntityRow, FSoftObjectPath(BPath));
			Mirror.Tick();
			TestTrue(TEXT("D's row is still hidden while A is deleted"), IsHidden(DRow));

			const RowHandle NewAEntityRow = AddEntityRow();
			Mirror.OnEntityRowAdded(NewAEntityRow, FSoftObjectPath(APath));
			Mirror.Tick();
			TestFalse(TEXT("D's row is shown once A is back"), IsHidden(DRow));
			TestTrue(TEXT("A's row is hidden by its entity row"), IsHidden(ARow));
			TestTrue(TEXT("B's row is hidden by its entity row"), IsHidden(BRow));
			TestRow(TEXT("D is under B's new entity row"), GetParentRow(DRow), NewBEntityRow);

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("MovesTheChildrenToTheNewRowOfARecreatedEntity", [this]()
		{
			if (Storage == nullptr || Table == InvalidTableHandle)
			{
				return;
			}
			FTreeHarness Harness(MakeWorld({ LevelPath, APath, BPath }));
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			Harness.Build();
			Mirror.Tick();
			const RowHandle ARow = Mirror.FindRow(Harness.Find(APath));
			const RowHandle BRow = Mirror.FindRow(Harness.Find(BPath));

			const RowHandle AEntityRow = AddEntityRow();
			Mirror.OnEntityRowAdded(AEntityRow, FSoftObjectPath(APath));
			Mirror.Tick();

			// A's entity is re-created: its row goes and a new one comes before the next pass
			RemoveEntityRow(AEntityRow);
			Mirror.OnEntityRowRemoved(AEntityRow);
			const RowHandle NewAEntityRow = AddEntityRow();
			Mirror.OnEntityRowAdded(NewAEntityRow, FSoftObjectPath(APath));
			TestTrue(TEXT("A's row stays hidden before the pass"), IsHidden(ARow));

			TestFalse(TEXT("No refresh: no row was shown or hidden"), Mirror.Tick());
			TestTrue(TEXT("A's row is still hidden after the pass"), IsHidden(ARow));
			TestRow(TEXT("B is still under A's new entity row"), GetParentRow(BRow), NewAEntityRow);
			if (const FEntityMetaDataNodeColumn* NodeColumn = GetNodeColumn(ARow))
			{
				TestRow(TEXT("A's row points at A's new entity row"), NodeColumn->LoadedEntityRow, NewAEntityRow);
			}

			Mirror.Detach(/*bRemoveRows=*/ true);
		});

		It("FollowsTheNewRowOfTheLevelEntity", [this]()
		{
			if (Storage == nullptr || Table == InvalidTableHandle)
			{
				return;
			}
			FTreeHarness Harness(MakeWorld({ LevelPath, APath, BPath, CPath }));
			FEntityMetaDataOutlinerMirror Mirror(*Storage, Table, nullptr, Harness.Tree);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			Harness.Build();
			Mirror.Tick();
			const FResolvedEntityId Root = Harness.Find(LevelPath);
			const RowHandle ARow = Mirror.FindRow(Harness.Find(APath));
			const RowHandle BRow = Mirror.FindRow(Harness.Find(BPath));
			const RowHandle CRow = Mirror.FindRow(Harness.Find(CPath));

			// The level entity is re-created: its row goes, and a new one comes before the next pass
			const RowHandle OldLevelRow = LevelRow;
			RemoveEntityRow(OldLevelRow);
			Mirror.OnEntityRowRemoved(OldLevelRow);
			LevelRow = AddEntityRow();
			Storage->AddColumns<FHideRowFromUITag>(LevelRow);
			Mirror.OnEntityRowAdded(LevelRow, FSoftObjectPath(LevelPath));
			TestFalse(TEXT("No refresh: no row was shown or hidden"), Mirror.Tick());

			TestEqual(TEXT("Still one row per node"), Mirror.NumRows(), 4);
			TestTrue(TEXT("The row of the level entity's node stays hidden"), IsHidden(Mirror.FindRow(Root)));
			if (const FEntityMetaDataNodeColumn* RootNodeColumn = GetNodeColumn(Mirror.FindRow(Root)))
			{
				TestRow(TEXT("The level entity's node is linked to the new level row"), RootNodeColumn->LoadedEntityRow, LevelRow);
			}
			TestRow(TEXT("A is under the new level row"), GetParentRow(ARow), LevelRow);
			TestRow(TEXT("C is under the new level row"), GetParentRow(CRow), LevelRow);
			TestRow(TEXT("B is still under A"), GetParentRow(BRow), ARow);
			TestFalse(TEXT("Nothing is left queued"), Mirror.HasQueuedChanges());

			Mirror.Detach(/*bRemoveRows=*/ true);
		});
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
