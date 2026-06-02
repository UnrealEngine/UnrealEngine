// Copyright Epic Games, Inc. All Rights Reserved.


#include "LevelInstanceFactory.h"

#include "ActorFolders/ActorFolderColumns.h"
#include "ActorDesc/TedsActorDescColumns.h"
#include "Columns/TedsLevelInstanceColumns.h"
#include "DataStorage/Features.h"
#include "DataStorage/Handles.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementFolderColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Engine/World.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "GameFramework/Actor.h"
#include "LevelInstance/LevelInstanceInterface.h"
#include "LevelInstance/LevelInstanceSubsystem.h"
#include "Modules/ModuleManager.h"
#include "TedsActorTableNames.h"
#include "WorldPartition/ActorDescContainerInstance.h"
#include "WorldPartition/WorldPartitionActorDescInstance.h"
#include "WorldPartition/WorldPartition.h"

namespace UE::Editor::DataStorage::LevelInstance::Private
{
	static void PropagateSyncToLIDescendants(ICoreProvider& Storage, FHierarchyHandle Hierarchy, RowHandle Row, bool bHide)
	{
		Storage.IterateChildren(Hierarchy, Row,
			[&Storage, Hierarchy, bHide](const ICoreProvider&, RowHandle Child) -> bool
			{
				if (bHide)
				{
					if (Storage.HasColumns<FLevelInstanceTag>(Child))
					{
						// Avoid adding the Hide tag here as it will cause a loop with the observer
						Storage.AddColumn<FPendingActorDescResyncTag>(Child);
						return true;
					}
					Storage.AddColumn<FHideRowFromUITag>(Child);
				}
				else
				{
					Storage.AddColumn<FPendingActorDescResyncTag>(Child);
					// Skip going over the children of this row if it is an LI as that will be handled by the Sync
					if (Storage.HasColumns<FLevelInstanceTag>(Child))
					{
						return true;
					}
				}

				PropagateSyncToLIDescendants(Storage, Hierarchy, Child, bHide);
				return true;
			});
	}

	struct FPropagateLevelInstanceSyncCommand
	{
		void operator()() const
		{
			if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
			{
				const FHierarchyHandle Hierarchy = Storage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
				if (!Storage->IsValidHierarchyHandle(Hierarchy))
				{
					return;
				}
				PropagateSyncToLIDescendants(*Storage, Hierarchy, Row, bHide);
			}
		}

		RowHandle Row = InvalidRowHandle;
		bool bHide = false;
	};
}

void UTedsLevelInstanceFactory::PreRegister(UE::Editor::DataStorage::ICoreProvider& InDataStorage)
{
	if (ILevelInstanceEditorModule* EditorModule = FModuleManager::GetModulePtr<ILevelInstanceEditorModule>("LevelInstanceEditor"))
	{
		EditorModule->OnLevelInstanceEditModeChanged().AddUObject(this, &UTedsLevelInstanceFactory::LevelInstanceEditModeChanged);
	}
	DataStorage = &InDataStorage;

	using namespace UE::Editor::DataStorage;
	CompatibilityProvider = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
}

void UTedsLevelInstanceFactory::PreShutdown(UE::Editor::DataStorage::ICoreProvider& InDataStorage)
{
	if (ILevelInstanceEditorModule* EditorModule = FModuleManager::GetModulePtr<ILevelInstanceEditorModule>("LevelInstanceEditor"))
	{
		EditorModule->OnLevelInstanceEditModeChanged().RemoveAll(this);
	}
}

void UTedsLevelInstanceFactory::LevelInstanceEditModeChanged(ILevelInstanceInterface* LevelInstanceInterface,
	ILevelInstanceEditorModule::ELevelInstanceEditMode LevelInstanceEditMode) const
{
	if (AActor* LevelInstanceActor = Cast<AActor>(LevelInstanceInterface))
	{
		using namespace UE::Editor::DataStorage;

		if (CompatibilityProvider)
		{
			if (const RowHandle Row = CompatibilityProvider->FindRowWithCompatibleObject(LevelInstanceActor); Row != InvalidRowHandle)
			{
				if (LevelInstanceEditMode == ILevelInstanceEditorModule::ELevelInstanceEditMode::None)
				{
					DataStorage->RemoveColumn<FLevelInstanceEditingColumn>(Row);
				}
				else
				{
					DataStorage->AddColumn<FLevelInstanceEditingColumn>(Row, { .EditMode = LevelInstanceEditMode });
				}
			}
		}
	}
}

void UTedsLevelInstanceFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& InDataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::Editor::DataStorage::ActorCompatibility;

	InDataStorage.RegisterQuery(
		Select(
			TEXT("Sync level instance tags on actor rows"),
			FProcessor(EQueryTickPhase::PrePhysics, InDataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
			{
				const AActor* Actor = Cast<AActor>(ObjectColumn.Object.Get());
				if (!Actor)
				{
					return;
				}

				if (Cast<ILevelInstanceInterface>(Actor))
				{
					Context.AddColumns<FLevelInstanceTag>(Row);
				}
				else
				{
					Context.RemoveColumns<FLevelInstanceTag>(Row);
				}

				if (Actor->IsInLevelInstance())
				{
					Context.AddColumns<FInLevelInstanceTag>(Row);
				}
				else
				{
					Context.RemoveColumns<FInLevelInstanceTag>(Row);
				}
			})
		.From(StandardActorTableName)
		.Where()
			.All<FTypedElementSyncFromWorldTag>()
		.Compile());

	InDataStorage.RegisterQuery(
		Select(
			TEXT("Sync level instance tags on actor desc rows"),
			FProcessor(EQueryTickPhase::PrePhysics, InDataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row,
				const FWorldPartitionHandleColumn& HandleColumn,
				const FTypedElementWorldColumn& WorldColumn)
			{
				const FWorldPartitionActorDescInstance* ActorDescInstance = *HandleColumn.Handle;
				if (!ActorDescInstance)
				{
					Context.RemoveColumns<FLevelInstanceTag>(Row);
					Context.RemoveColumns<FInLevelInstanceTag>(Row);
					return;
				}

				Context.RemoveColumns<FPendingActorDescResyncTag>(Row);

				if (const UClass* NativeClass = ActorDescInstance->GetActorNativeClass();
					NativeClass && NativeClass->ImplementsInterface(ULevelInstanceInterface::StaticClass()))
				{
					Context.AddColumns<FLevelInstanceTag>(Row);
				}
				else
				{
					Context.RemoveColumns<FLevelInstanceTag>(Row);
				}

				bool bInsideLevelInstance = false;
				if (UWorld* World = WorldColumn.World.Get())
				{
					if (const ULevelInstanceSubsystem* LevelInstanceSubsystem = UWorld::GetSubsystem<ULevelInstanceSubsystem>(World))
					{
						if (const UActorDescContainerInstance* ContainerInstance = ActorDescInstance->GetContainerInstance())
						{
							if (const UWorld* OuterWorld = ContainerInstance->GetTypedOuter<UWorld>())
							{
								bInsideLevelInstance = LevelInstanceSubsystem->GetOwningLevelInstance(OuterWorld->PersistentLevel) != nullptr;
							}
						}
					}
				}

				if (bInsideLevelInstance)
				{
					Context.AddColumns<FInLevelInstanceTag>(Row);
				}
				else
				{
					Context.RemoveColumns<FInLevelInstanceTag>(Row);
				}
			})
		.Where()
			.All<FActorDescTag, FTypedElementSyncFromWorldTag>()
		.Compile());

	InDataStorage.RegisterQuery(
		Select(
			TEXT("Sync level instance tag on folder rows"),
			FProcessor(EQueryTickPhase::DuringPhysics, InDataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FFolderCompatibilityColumn& FolderColumn)
			{
				if (const ILevelInstanceInterface* LevelInstance = Cast<ILevelInstanceInterface>(FolderColumn.Folder.GetRootObjectPtr()))
				{
					Context.AddColumns<FInLevelInstanceTag>(Row);
					if (!LevelInstance->IsEditing() && !LevelInstance->IsEditingPropertyOverrides())
					{
						Context.AddColumns<FHideRowFromUITag>(Row);
					}
					else
					{
						Context.RemoveColumns<FHideRowFromUITag>(Row);
					}
				}
				else
				{
					Context.RemoveColumns<FInLevelInstanceTag>(Row);
				}
			})
		.Where()
			.All<FFolderTag, FTypedElementSyncFromWorldTag>()
		.Compile());
	
	InDataStorage.RegisterQuery(
		Select(
			TEXT("Propagate hidden state to Level Instance children on add"),
			FObserver::OnAdd<FHideRowFromUITag>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row)
			{
				Context.PushCommand(LevelInstance::Private::FPropagateLevelInstanceSyncCommand
				{
					.Row = Row,
					.bHide = true
				});
			})
		.Where(TColumn<FLevelInstanceTag>() && TColumn<FActorDescTag>())
		.Compile());

	InDataStorage.RegisterQuery(
		Select(
			TEXT("Propagate show state to Level Instance children on add"),
			FObserver::OnRemove<FHideRowFromUITag>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row)
			{
				Context.PushCommand(LevelInstance::Private::FPropagateLevelInstanceSyncCommand
				{
					.Row = Row,
					.bHide = false
				});
			})
		.Where(TColumn<FLevelInstanceTag>() && TColumn<FActorDescTag>())
		.Compile());
	
	InDataStorage.RegisterQuery(
		Select(
			TEXT("Re-stamp sync tag for deferred Level Instance children"),
			FProcessor(EQueryTickPhase::PrePhysics, InDataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row)
			{
				Context.AddColumns<FTypedElementSyncFromWorldTag>(Row);
			})
		.Where(TColumn<FPendingActorDescResyncTag>())
		.Compile());
}
