// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ActorFolderFactory.h"

#include "ActorFolders/TedsActorFolderUtils.h"
#include "Editor.h"
#include "EditorActorFolders.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementFolderColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "EngineUtils.h"
#include "ActorFolders/ActorFolderColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementVisibilityColumns.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ActorFolderFactory)

void UTedsActorFolderFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& InDataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::ActorFolders;

	TableHandle Table = InDataStorage.RegisterTable(
		UE::Editor::DataStorage::TTypedElementColumnTypeList<
		FFolderTag, FFolderCompatibilityColumn, FTypedElementLabelColumn, FTypedElementLabelHashColumn, FSlateColorColumn, FExpandedInUITag,
		FVisibleInEditorColumn, FFolderVisibilityDirtyTag>(),
	GetActorFolderTableName());

	// Actor folders are registered with TEDS Compat for proper undo/redo support, old FFolders are handled manually in UWorldFolders
	if (ICompatibilityProvider* DataStorageCompat = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName))
	{
		DataStorageCompat->RegisterTypeTableAssociation(UActorFolder::StaticClass(), Table);
	}
}

void UTedsActorFolderFactory::PreRegister(UE::Editor::DataStorage::ICoreProvider& InDataStorage)
{
	using namespace UE::Editor::DataStorage;
	Super::PreRegister(InDataStorage);

	const IConsoleVariable* TedsFoldersCvar = IConsoleManager::Get().FindConsoleVariable(TEXT("TEDS.Feature.Folders"));
	if (TedsFoldersCvar && TedsFoldersCvar->GetBool())
	{
		FWorldDelegates::OnPostWorldInitialization.AddUObject(this, &UTedsActorFolderFactory::PostWorldInitialized);
		UE::Editor::PIE::OnEnd.AddUObject( this, &UTedsActorFolderFactory::OnEndPIE );
		FWorldDelegates::LevelRemovedFromWorld.AddUObject(this, &UTedsActorFolderFactory::OnLevelRemovedFromWorld);
	}
}

void UTedsActorFolderFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& InDataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	
	const IConsoleVariable* TedsFoldersCvar = IConsoleManager::Get().FindConsoleVariable(TEXT("TEDS.Feature.Folders"));
	if (TedsFoldersCvar && TedsFoldersCvar->GetBool())
	{
		// For old FFolders (not actor folders), there is actually no separate folder for PIE according to UWorldFolders. The Outliner simply queries
		// an actor's parent folder and adds a row to the UI representing it. To match that behavior for now but make some improvements, we keep that same
		// mechanism of actors in PIE registering their parent folders recursively but also add them to TEDS (but NOT to UWorldFolders so there's no risk 
		// of breaking old workflows)
		const FHierarchyHandle EditorObjectHierarchy = InDataStorage.FindHierarchyByName("EditorObjectHierarchy");
		if (InDataStorage.IsValidHierarchyHandle(EditorObjectHierarchy))
		{
			const UScriptStruct* ChildTag = InDataStorage.GetChildTagType(EditorObjectHierarchy);
			// The Relations backend has no child tag, and leaving the filter out would run this on every actor every frame. There, actors
			// whose parent folder isn't registered yet carry the unresolved-parent column instead. Null with a child tag (All ignores it).
			const UScriptStruct* WaitingForParent = ChildTag ? nullptr : InDataStorage.GetUnresolvedParentColumnType(EditorObjectHierarchy);
			InDataStorage.RegisterQuery(
			Select(
				TEXT("Check for actors with no parents for an owning folder and add"),
				FProcessor(EQueryTickPhase::PrePhysics, InDataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage)),
				[&InDataStorage](IQueryContext& Context, RowHandle RowHandle, const FTypedElementUObjectColumn& ActorColumn, 
					const FTypedElementWorldColumn& WorldColumn, const FTypedElementLevelColumn& LevelColumn)
				{
					bool bExpandByDefault = true;
					if (const ULevel* Level = LevelColumn.Level.Get(); Level && !Level->IsUsingActorFolders() && !Level->IsPersistentLevel())
					{
						bExpandByDefault = false;
					}
					else if (!Context.HasColumn<FPieObjectTag>())
					{
						// Persistent/actor-folder levels are owned by UWorldFolders and will be handled there
						return;
					}
					if (AActor* Actor = Cast<AActor>(ActorColumn.Object))
					{
						FFolder Folder = Actor->GetFolder();
					
						if(!Folder.IsNone())
						{
							constexpr bool bRecursivelyAddParents = true;
							
							ActorFolders::RegisterFolderInTeds(Context, &InDataStorage, Folder, WorldColumn.World, 
								bRecursivelyAddParents, bExpandByDefault);
						}
					}
				})
			.From("Editor_StandardActorTable") // StandardActorTableName can't be used due to circular dependencies
			.Where()
				.All(WaitingForParent)
				.None({ChildTag, FHideRowFromUITag::StaticStruct()}) // We only want folders for actors visible in the UI
			.Compile());
		}
	}
}

void UTedsActorFolderFactory::PreShutdown(UE::Editor::DataStorage::ICoreProvider& InDataStorage)
{
	const IConsoleVariable* TedsFoldersCvar = IConsoleManager::Get().FindConsoleVariable(TEXT("TEDS.Feature.Folders"));
	if (TedsFoldersCvar && TedsFoldersCvar->GetBool())
	{
		FWorldDelegates::OnPostWorldInitialization.RemoveAll(this);
		UE::Editor::PIE::OnEnd.RemoveAll(this);
		FWorldDelegates::LevelRemovedFromWorld.RemoveAll(this);
	}
	
	Super::PreShutdown(InDataStorage);
}

void UTedsActorFolderFactory::PostWorldInitialized(UWorld* World, const UWorld::InitializationValues InitializationValues)
{
	// With old FFolders (non actor-folders), the legacy behavior was to only create the folders lazily when they were requested by the Outliner UI.
	// This means if the Outliner is closed no folders are added to TEDS. Actor folders on the other hand go through ULevel::FixupActorFolders which
	// implicitly loads them from disk into memory.
	
	// To work around this we explicitly load folders when the world is initialized when the TEDS integration is enabled
	if (GEditor && World)
	{
		FActorFolders::Get().InitializeForWorld(*World);
	}
}

void UTedsActorFolderFactory::OnEndPIE(const bool)
{
	using namespace UE::Editor::DataStorage;
	
	// One ending PIE, we can simply remove all the PIE folders at once instead of needing to do it per actor to mirror how they were added
	if (ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		DataStorage->RemoveAllRowsWithColumns({FPieObjectTag::StaticStruct(), FFolderCompatibilityColumn::StaticStruct()});
	}
}

void UTedsActorFolderFactory::OnLevelRemovedFromWorld(ULevel* InLevel, UWorld* InWorld)
{
	using namespace UE::Editor::DataStorage;

	// Actor folder levels manage their own rows in TEDS Compat / ULevel::FixupActorFolders, so there is nothing for us to clean up here.
	// FActorFolders::Get below asserts on GEditor, which -game/-server processes of an editor binary never have.
	if (!GEditor || !InLevel || !InWorld || InLevel->IsUsingActorFolders() || InLevel->IsPersistentLevel())
	{
		return;
	}

	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		TSet<FFolder> FoldersToRemove;
		
		// Non-actor folders have no engine-side registry and can only be gotten from the actors within a Level
		for (const AActor* Actor : InLevel->Actors)
		{
			if (Actor)
			{
				FFolder Folder = Actor->GetFolder();
				while (!Folder.IsNone() && !Folder.GetActorFolder())
				{
					bool bAlreadyPresent = false;
					FoldersToRemove.Add(Folder, &bAlreadyPresent);
					if (bAlreadyPresent)
					{
						// This folder (and its ancestors) was already collected via another actor
						break;
					}
					Folder = Folder.GetParent();
				}
			}
		}

		for (const FFolder& Folder : FoldersToRemove)
		{
			// Never remove a folder UWorldFolders owns
			if (!FActorFolders::Get().ContainsFolder(*InWorld, Folder))
			{
				ActorFolders::UnregisterFolderFromTeds(Storage, Folder);
			}
		}
	}
}
