// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EntityClassMetaData.h"
#include "EntityMetaDataPackageScan.h"
#include "EntityMetaDataStore.h"
#include "EntityTransformMetadata.h"
#include "EntityWorldMetaData.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/IConsoleManager.h"
#include "MetaDataViewer/EntityMetaDataEventLog.h"
#include "MetaDataViewer/EntityMetaDataTreeModel.h"
#include "MetaDataViewer/SEntityMetaDataViewer.h"
#include "Misc/AutomationTest.h"
#include "StructUtils/InstancedStruct.h"
#include "Subsystems/SubsystemCollection.h"
#include "Widgets/Docking/SDockTab.h"

namespace UE::EntityMetaData::Editor::Tests
{
	static const TCHAR* WorldPackage = TEXT("/Temp/EntityMetaDataViewerTest");
	static const TCHAR* ExternalPackage = TEXT("/Temp/EntityMetaDataViewerTest/X");
	static const TCHAR* LevelPath = TEXT("/Temp/EntityMetaDataViewerTest.EntityMetaDataViewerTest:PersistentLevel.LevelEntity");
	static const TCHAR* APath = TEXT("/Temp/EntityMetaDataViewerTest.EntityMetaDataViewerTest:PersistentLevel.LevelEntity.A");
	static const TCHAR* BPath = TEXT("/Temp/EntityMetaDataViewerTest.EntityMetaDataViewerTest:PersistentLevel.LevelEntity.A.B");
	static const TCHAR* XPath = TEXT("/Temp/EntityMetaDataViewerTest.EntityMetaDataViewerTest:PersistentLevel.LevelEntity.A.X");
	static const TCHAR* PrefabClass = TEXT("/Temp/Prefab.Prefab_C");

	static FPackageEntity& AddEntity(FPackageContents& Contents, const TCHAR* Path)
	{
		FPackageEntity& Entity = Contents.Entities.AddDefaulted_GetRef();
		Entity.Path = FSoftObjectPath(Path);
		return Entity;
	}

	/** The world package: the level entity, A (a prefab instance with a transform) owning externally saved children, and B under A. */
	static FPackageContents MakeWorld()
	{
		FPackageContents World;
		World.PackageName = FName(WorldPackage);
		AddEntity(World, LevelPath);
		FPackageEntity& A = AddEntity(World, APath);
		A.ClassPath = FTopLevelAssetPath(PrefabClass);
		A.bHasExternalChildren = true;
		FEntityTransformMetadata Transform;
		Transform.LocalTransform = FTransform(FVector(1.0, 2.0, 3.0));
		A.Metadata.AddDefaulted_GetRef().Value = FInstancedStruct::Make(Transform);
		AddEntity(World, BPath);
		return World;
	}

	/** X, saved in its own package under A. */
	static FPackageContents MakeExternal()
	{
		FPackageContents External;
		External.PackageName = FName(ExternalPackage);
		AddEntity(External, XPath).bExternalPackage = true;
		return External;
	}

	static bool HasChild(const FEntityMetaDataTreeItem& Item, const TCHAR* Path)
	{
		return Item.FilteredChildren.ContainsByPredicate([Path](const TSharedPtr<FEntityMetaDataTreeItem>& Child)
		{
			return Child->Path == FSoftObjectPath(Path);
		});
	}

	/** Whether the event has a line about the entity containing the text. */
	static bool HasLine(const FEntityMetaDataEvent& Event, const TCHAR* EntityPath, const FString& Text)
	{
		return Event.Lines.ContainsByPredicate([EntityPath, &Text](const FEntityMetaDataEventLine& Line)
		{
			return Line.EntityPath == FSoftObjectPath(EntityPath) && Line.Text.Contains(Text);
		});
	}

	BEGIN_DEFINE_SPEC(FEntityMetaDataViewerSpec, "SceneGraph.EntityMetaData.Viewer", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		/**
		 * Turns SceneGraph.EntityMetaData.Enabled on and creates the subsystems on the editor and the loaded worlds, unless they
		 * already exist. DisableSubsystems undoes what EnableSubsystems did.
		 */
		void EnableSubsystems();
		void DisableSubsystems();
		bool bSubsystemsEnabledByTest = false;
	END_DEFINE_SPEC(FEntityMetaDataViewerSpec)

	void FEntityMetaDataViewerSpec::EnableSubsystems()
	{
		if (IsEnabled())
		{
			return;
		}

		IConsoleVariable* EnabledCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SceneGraph.EntityMetaData.Enabled"));
		if (!TestNotNull(TEXT("SceneGraph.EntityMetaData.Enabled is registered"), EnabledCVar))
		{
			return;
		}

		EnabledCVar->Set(true, ECVF_SetByCode);
		bSubsystemsEnabledByTest = true;

		// The class metadata first: the world metadata subscribes to it when it initializes
		FSubsystemCollectionBase::ActivateExternalSubsystem(UEntityClassMetaData::StaticClass());
		FSubsystemCollectionBase::ActivateExternalSubsystem(UEntityWorldMetaData::StaticClass());
	}

	void FEntityMetaDataViewerSpec::DisableSubsystems()
	{
		if (!bSubsystemsEnabledByTest)
		{
			return;
		}

		bSubsystemsEnabledByTest = false;
		if (IConsoleVariable* EnabledCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SceneGraph.EntityMetaData.Enabled")))
		{
			EnabledCVar->Unset(ECVF_SetByCode);
		}

		FSubsystemCollectionBase::DeactivateExternalSubsystem(UEntityWorldMetaData::StaticClass());
		FSubsystemCollectionBase::DeactivateExternalSubsystem(UEntityClassMetaData::StaticClass());
	}

	void FEntityMetaDataViewerSpec::Define()
	{
		Describe("FEntityMetaDataTreeModel", [this]()
		{
			It("MirrorsTheStoreTree", [this]()
			{
				FEntityMetaDataStore Store;
				Store.ApplyPackage(MakeWorld());
				Store.ApplyPackage(MakeExternal());

				FEntityMetaDataTreeModel Model;
				Model.Rebuild(Store);
				TestEqual(TEXT("One item per entity"), Model.Num(), Store.Num());
				TestEqual(TEXT("Nothing filtered out"), Model.NumFiltered(), Store.Num());
				if (!TestEqual(TEXT("The level entity is the only root"), Model.GetFilteredRoots().Num(), 1))
				{
					return;
				}

				const TSharedPtr<FEntityMetaDataTreeItem> A = Model.FindItem(FSoftObjectPath(APath));
				const TSharedPtr<FEntityMetaDataTreeItem> X = Model.FindItem(FSoftObjectPath(XPath));
				if (!TestNotNull(TEXT("A"), A.Get()) || !TestNotNull(TEXT("X"), X.Get()))
				{
					return;
				}
				TestTrue(TEXT("A is under the level entity"), HasChild(*Model.GetFilteredRoots()[0], APath));
				TestTrue(TEXT("B is under A"), HasChild(*A, BPath));
				TestTrue(TEXT("X is under A, across packages"), HasChild(*A, XPath));
				TestTrue(TEXT("X knows its parent"), X->Parent.Pin() == A);
				TestEqual(TEXT("A's name"), A->Name, FName(TEXT("A")));
				TestEqual(TEXT("A's class"), A->ClassPath, FTopLevelAssetPath(PrefabClass));
				TestEqual(TEXT("A's package"), A->PackageName, FName(WorldPackage));
				TestEqual(TEXT("A's metadata"), A->NumMetadataStructs, 1);
				TestTrue(TEXT("A owns external children"), A->bHasExternalChildren);
				TestTrue(TEXT("X is saved externally"), X->bExternalPackage);
				TestEqual(TEXT("X's package"), X->PackageName, FName(ExternalPackage));
				TestFalse(TEXT("Read from files, not gathered live"), A->bGatheredLive);
			});

			It("FiltersByPathOrClassKeepingAncestors", [this]()
			{
				FEntityMetaDataStore Store;
				Store.ApplyPackage(MakeWorld());
				Store.ApplyPackage(MakeExternal());
				FEntityMetaDataTreeModel Model;
				Model.Rebuild(Store);

				Model.SetFilterText(TEXT("A.B"));
				TestEqual(TEXT("B and its ancestors"), Model.NumFiltered(), 3);
				const TSharedPtr<FEntityMetaDataTreeItem> A = Model.FindItem(FSoftObjectPath(APath));
				TestTrue(TEXT("B is kept"), HasChild(*A, BPath));
				TestFalse(TEXT("X is filtered out"), HasChild(*A, XPath));
				TestTrue(TEXT("A passes for its descendant"), A->bPassesFilter);
				TestFalse(TEXT("X is marked hidden"), Model.FindItem(FSoftObjectPath(XPath))->bPassesFilter);

				Model.SetFilterText(TEXT("prefab_c"));
				TestEqual(TEXT("A by its class, case-insensitively, and the level entity"), Model.NumFiltered(), 2);
				TestTrue(TEXT("A's children do not match"), A->FilteredChildren.IsEmpty());

				Model.SetFilterText(TEXT("NoSuchEntity"));
				TestEqual(TEXT("Nothing matches"), Model.NumFiltered(), 0);
				TestTrue(TEXT("No roots"), Model.GetFilteredRoots().IsEmpty());

				Model.SetFilterText(FString());
				TestEqual(TEXT("Everything is back"), Model.NumFiltered(), Store.Num());
				TestTrue(TEXT("X is shown again"), Model.FindItem(FSoftObjectPath(XPath))->bPassesFilter);
			});

			It("FollowsStoreUpdatesAndKeepsTheFilter", [this]()
			{
				FEntityMetaDataStore Store;
				Store.ApplyPackage(MakeWorld());
				Store.ApplyPackage(MakeExternal());
				FEntityMetaDataTreeModel Model;
				Model.Rebuild(Store);
				Model.SetFilterText(TEXT(".X"));
				TestEqual(TEXT("X and its ancestors"), Model.NumFiltered(), 3);

				Store.RemovePackage(FName(ExternalPackage));
				Model.Rebuild(Store);
				TestNull(TEXT("X is gone"), Model.FindItem(FSoftObjectPath(XPath)).Get());
				TestEqual(TEXT("Three entities left"), Model.Num(), 3);
				TestEqual(TEXT("The filter still applies"), Model.GetFilterText(), FString(TEXT(".X")));
				TestEqual(TEXT("Nothing matches it anymore"), Model.NumFiltered(), 0);
			});
		});

		Describe("FEntityMetaDataEventLog", [this]()
		{
			It("DescribesEveryKindOfStoreChange", [this]()
			{
				FEntityMetaDataStore Store;
				FEntityMetaDataEventLog Log;
				Store.OnChanging().AddRaw(&Log, &FEntityMetaDataEventLog::HandleStoreChanging);
				auto Apply = [&Store, &Log](const FPackageContents& Contents)
				{
					FEntityMetaDataChanges Changes;
					Store.ApplyPackage(Contents, &Changes);
					Log.HandleStoreChanged(Store, Changes);
				};

				Apply(MakeWorld());
				Apply(MakeExternal());
				if (!TestEqual(TEXT("One event per change"), Log.GetEvents().Num(), 2))
				{
					return;
				}
				const FEntityMetaDataEvent& Added = *Log.GetEvents()[0];
				TestEqual(TEXT("A store change"), Added.Kind, EEntityMetaDataEventKind::StoreChanged);
				TestTrue(TEXT("Counts in the summary"), Added.Summary.StartsWith(TEXT("3 added, 0 updated, 0 reparented, 0 removed")));
				TestTrue(TEXT("The package and how it was read"), Added.Summary.Contains(TEXT("/Temp/EntityMetaDataViewerTest (read from file)")));
				TestTrue(TEXT("A's addition, with its class"), HasLine(Added, APath, TEXT("Prefab_C")));
				TestTrue(TEXT("A's addition, with its parent"), HasLine(Added, APath, FString::Printf(TEXT("parent %s"), LevelPath)));
				TestTrue(TEXT("A's addition, with its metadata"), HasLine(Added, APath, TEXT("EntityTransformMetadata: ")));

				// A moves, B is no longer saved
				FPackageContents Changed = MakeWorld();
				Changed.Entities[1].Metadata[0].Value.GetMutable<FEntityTransformMetadata>().LocalTransform = FTransform(FVector(4.0, 5.0, 6.0));
				Changed.Entities.RemoveAt(2);
				Apply(Changed);
				const FEntityMetaDataEvent& Updated = *Log.GetEvents().Last();
				TestTrue(TEXT("Counts in the summary"), Updated.Summary.StartsWith(TEXT("0 added, 1 updated, 0 reparented, 1 removed")));
				TestTrue(TEXT("A's changed field"), HasLine(Updated, APath, TEXT("EntityTransformMetadata.LocalTransform: ")));
				TestTrue(TEXT("The new value"), HasLine(Updated, APath, TEXT("X=4.0")));
				TestTrue(TEXT("B's removal, from its copy"), HasLine(Updated, BPath, TEXT("Removed")));

				// Without the world package, X loses its parent
				FEntityMetaDataChanges Changes;
				Store.RemovePackage(FName(WorldPackage), &Changes);
				Log.HandleStoreChanged(Store, Changes);
				const FEntityMetaDataEvent& Removed = *Log.GetEvents().Last();
				TestTrue(TEXT("X becomes a root"), HasLine(Removed, XPath, FString::Printf(TEXT("%s -> <root>"), APath)));
				TestTrue(TEXT("The reparented entity's package in the summary"), Removed.Summary.Contains(ExternalPackage));
				TestTrue(TEXT("A's removal keeps its class"), HasLine(Removed, APath, TEXT("Prefab_C")));
				TestTrue(TEXT("A's removal keeps its parent"), HasLine(Removed, APath, FString::Printf(TEXT("parent %s"), LevelPath)));
				TestTrue(TEXT("A's removal keeps its metadata"), HasLine(Removed, APath, TEXT("EntityTransformMetadata: ")));
			});

			It("ShowsReplacedObjectReferencesBeforeAndAfter", [this]()
			{
				UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
				UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
				if (!Cube || !Sphere)
				{
					AddError(TEXT("No cube or sphere mesh"));
					return;
				}

				FPackageContents World = MakeWorld();
				World.Entities[1].Metadata[0].Value.GetMutable<FEntityTransformMetadata>().Origin = Cube;
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				FEntityMetaDataEventLog Log;
				Store.OnChanging().AddRaw(&Log, &FEntityMetaDataEventLog::HandleStoreChanging);

				TMap<UObject*, UObject*> ReplacementMap;
				ReplacementMap.Add(Cube, Sphere);
				FEntityMetaDataChanges Changes;
				Store.ReplaceObjectReferences(ReplacementMap, &Changes);
				Log.HandleStoreChanged(Store, Changes);

				if (TestEqual(TEXT("One event"), Log.GetEvents().Num(), 1))
				{
					TestTrue(TEXT("The reference before and after"), HasLine(*Log.GetEvents()[0], APath, TEXT("Cube.Cube")));
					TestTrue(TEXT("The replacement"), HasLine(*Log.GetEvents()[0], APath, TEXT("Sphere.Sphere")));
				}
			});

			It("KeepsTheNewestEvents", [this]()
			{
				FEntityMetaDataEventLog Log;
				for (int32 Index = 0; Index < FEntityMetaDataEventLog::MaxEvents + 5; ++Index)
				{
					FEntityMetaDataEvent Event;
					Event.Summary = FString::FromInt(Index);
					Log.Add(MoveTemp(Event));
				}
				TestEqual(TEXT("Capped"), Log.GetEvents().Num(), FEntityMetaDataEventLog::MaxEvents);
				TestEqual(TEXT("The oldest were dropped"), Log.GetEvents()[0]->Summary, FString(TEXT("5")));

				Log.Clear();
				TestEqual(TEXT("Cleared"), Log.GetEvents().Num(), 0);
			});
		});

		Describe("SEntityMetaDataViewer", [this]()
		{
			BeforeEach([this]()
			{
				EnableSubsystems();
			});

			AfterEach([this]()
			{
				DisableSubsystems();
			});

			It("ShowsTheEditorWorldStore", [this]()
			{
				UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
				const UEntityWorldMetaData* MetaData = UEntityWorldMetaData::Get(EditorWorld);
				if (!FSlateApplication::IsInitialized() || !MetaData)
				{
					AddError(TEXT("No Slate application or no UEntityWorldMetaData on the editor world"));
					return;
				}

				const TSharedRef<SEntityMetaDataViewer> Viewer = SNew(SEntityMetaDataViewer);
				TestEqual(TEXT("One item per entity of the store"), Viewer->GetModel().Num(), MetaData->GetStore().Num());
			});

			It("OpensAsATab", [this]()
			{
				if (!FSlateApplication::IsInitialized())
				{
					AddError(TEXT("No Slate application"));
					return;
				}

				const TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->TryInvokeTab(FEntityMetaDataViewerTab::TabId);
				if (TestNotNull(TEXT("The tab spawned"), Tab.Get()))
				{
					Tab->RequestCloseTab();
				}
			});
		});
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
