// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGManagedResourceContainer.h"

#include "PCGGraphExecutionStateInterface.h"
#include "PCGManagedResource.h"
#include "PCGModule.h"
#include "Helpers/PCGActorHelpers.h"
#include "Utils/PCGGeneratedResourcesLogging.h"

#include "UObject/Package.h"

#if WITH_EDITOR
#include "Editor.h"
#include "EditorActorFolders.h"
#endif

void FPCGManagedResourceContainer::SetOwner(IPCGGraphExecutionSource* InOwner)
{
	Owner = InOwner;
}

void FPCGManagedResourceContainer::AddManagedResource(UPCGManagedResource* InManagedResource)
{
	AddManagedResourceInternal(InManagedResource, Owner->GetExecutionState().GetManagedResourceContainerLock());
}

void FPCGManagedResourceContainer::AddManagedResourceNoLock(UPCGManagedResource* InManagedResource)
{
	AddManagedResourceInternal(InManagedResource, nullptr);
}

void FPCGManagedResourceContainer::AddManagedResourceInternal(UPCGManagedResource* InManagedResource, FTransactionallySafeCriticalSection* InLock)
{
	PCGGeneratedResourcesLogging::LogAddToManagedResources(Owner, InManagedResource);
	if (InManagedResource)
	{
		PCG::TScopeLock ResourcesLock(InLock);
		ensure(!bAreResourcesInaccessible);
		GeneratedResources.Add(InManagedResource);
		Owner->GetExecutionState().OnManagedResourceAdded(InManagedResource);
	}
}

void FPCGManagedResourceContainer::RemoveManagedResourceAtNoLock(int32 ResourceIndex)
{
	GeneratedResources.RemoveAtSwap(ResourceIndex);
}
void FPCGManagedResourceContainer::RemoveManagedResourceNoLock(UPCGManagedResource* InManagedResource)
{
	GeneratedResources.Remove(InManagedResource);
}

void FPCGManagedResourceContainer::SetManagedResources(const TArray<TObjectPtr<UPCGManagedResource>>& InManagedResources)
{
	PCG::TScopeLock ResourcesLock(Owner->GetExecutionState().GetManagedResourceContainerLock());

	// We expect the GeneratedResources to be empty here, as otherwise they might not be taken care of properly - they
	// will be lost down below, but this should not happen. However, if the GeneratedResources are marked as Visible,
	// then they will be copied over during BP duplication, hence why this will happen, hence the ensure here.
	ensure(GeneratedResources.IsEmpty());

	GeneratedResources = InManagedResources;

	// Remove any null entries
	for (int32 ResourceIndex = GeneratedResources.Num() - 1; ResourceIndex >= 0; --ResourceIndex)
	{
		if (!GeneratedResources[ResourceIndex])
		{
			GeneratedResources.RemoveAtSwap(ResourceIndex);
		}
	}
}

TArray<TObjectPtr<UPCGManagedResource>> FPCGManagedResourceContainer::GetManagedResourcesCopy() const
{
	TArray<TObjectPtr<UPCGManagedResource>> ManagedResourcesCopy;
	
	{
		PCG::TScopeLock ResourcesLock(Owner->GetExecutionState().GetManagedResourceContainerLock());
		ManagedResourcesCopy = GeneratedResources;
	}

	return ManagedResourcesCopy;
}

void FPCGManagedResourceContainer::CleanupUnusedManagedResources()
{
	PCGGeneratedResourcesLogging::LogCleanupUnusedManagedResources(Owner, GeneratedResources);

	TSet<TSoftObjectPtr<AActor>> ActorsToDelete;

	{
		PCG::TScopeLock ResourcesLock(Owner->GetExecutionState().GetManagedResourceContainerLock());
		ensure(!bAreResourcesInaccessible);
		for (int32 ResourceIndex = GeneratedResources.Num() - 1; ResourceIndex >= 0; --ResourceIndex)
		{
			UPCGManagedResource* Resource = GetValid(GeneratedResources[ResourceIndex]);

			PCGGeneratedResourcesLogging::LogCleanupUnusedManagedResourcesResource(Owner, Resource);

			if (!Resource)
			{
				UE_LOG(LogPCG, Error, TEXT("[UPCGComponent::CleanupUnusedManagedResources] Null generated resource encountered on execution source \"%s\"."), *Owner->GetExecutionState().GetDebugName());
			}

			if (!Resource || Resource->ReleaseIfUnused(ActorsToDelete))
			{
#if WITH_EDITOR
				if (Resource && !Resource->IsMarkedTransientOnLoad())
				{
					Resource->Rename(nullptr, GetTransientPackage(), REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional);
				}
#endif
				GeneratedResources.RemoveAtSwap(ResourceIndex);
			}
		}
	}

	if (ActorsToDelete.Num() > 0)
	{
		UPCGActorHelpers::DeleteActors(Owner->GetExecutionState().GetWorld(), ActorsToDelete.Array());
	}

	PCGGeneratedResourcesLogging::LogCleanupUnusedManagedResourcesFinished(Owner, GeneratedResources);
}

void FPCGManagedResourceContainer::Cleanup(bool bReleaseManagedResources)
{
	TSet<TSoftObjectPtr<AActor>> ActorsToDelete;
	FPCGManagedActorLoadingScope Scope;

	if (!bReleaseManagedResources && UPCGManagedResource::DebugForcePurgeAllResourcesOnGenerate())
	{
		bReleaseManagedResources = true;
	}

	PCG::TScopeLock ResourcesLock(Owner->GetExecutionState().GetManagedResourceContainerLock());
	ensure(!bAreResourcesInaccessible);
	Scope.AddResources(Owner, GeneratedResources);
	for (int32 ResourceIndex = GeneratedResources.Num() - 1; ResourceIndex >= 0; --ResourceIndex)
	{
		// Note: resources can be null here in some loading + bp object cases
		UPCGManagedResource* Resource = GeneratedResources[ResourceIndex];

		PCGGeneratedResourcesLogging::LogCleanupLocalImmediateResource(Owner, Resource);

		if (!Resource || Resource->Release(bReleaseManagedResources, ActorsToDelete))
		{
#if WITH_EDITOR
			if (Resource && !Resource->IsMarkedTransientOnLoad())
			{
				Resource->Rename(nullptr, GetTransientPackage(), REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional);
			}
#endif

			GeneratedResources.RemoveAt(ResourceIndex);
		}
	}

	UPCGActorHelpers::DeleteActors(Owner->GetExecutionState().GetWorld(), ActorsToDelete.Array());
}

void FPCGManagedResourceContainer::ForEachManagedResource(TFunctionRef<void(UPCGManagedResource*)> InFunction)
{
	PCG::TScopeLock ResourcesLock(Owner->GetExecutionState().GetManagedResourceContainerLock());
	ensure(!bAreResourcesInaccessible);
	for (TObjectPtr<UPCGManagedResource>& ManagedResource : GeneratedResources)
	{
		if (ManagedResource)
		{
			InFunction(ManagedResource);
		}
	}
}

void FPCGManagedResourceContainer::ForEachConstManagedResource(TFunctionRef<void(const UPCGManagedResource*)> InFunction) const
{
	PCG::TScopeLock ResourcesLock(Owner->GetExecutionState().GetManagedResourceContainerLock());
	ensure(!bAreResourcesInaccessible);
	for (const TObjectPtr<UPCGManagedResource>& ManagedResource : GeneratedResources)
	{
		if (ManagedResource)
		{
			InFunction(ManagedResource);
		}
	}
}

bool FPCGManagedResourceContainer::IsAnyObjectManagedByResource(const TArrayView<const UObject*> InObjects) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGManagedResourceContainer::IsAnyObjectManagedByResource);

	if (!ensure(!bAreResourcesInaccessible))
	{
		return false;
	}

	bool bIsManagedByResource = false;
	ForEachConstManagedResource([&bIsManagedByResource, &InObjects](const UPCGManagedResource* ManagedResource)
	{
		if (bIsManagedByResource || !ManagedResource)
		{
			return;
		}

		for (const UObject* Object : InObjects)
		{
			if (ManagedResource->IsManaging(Object))
			{
				bIsManagedByResource = true;
				break;
			}
		}
	});

	return bIsManagedByResource;
}

#if WITH_EDITOR

void FPCGManagedResourceContainer::MarkResourcesAsTransientOnLoad()
{
	for (TObjectPtr<UPCGManagedResource>& GeneratedResource : GeneratedResources)
	{
		if (GeneratedResource)
		{
			GeneratedResource->MarkTransientOnLoad();
		}
	}

	LoadedPreviewResources = GeneratedResources;
}

bool FPCGManagedResourceContainer::ChangeTransientState(EPCGEditorDirtyMode NewEditingMode)
{
	bool bShouldMarkDirty = false;

	PCG::TScopeLock ResourcesLock(Owner->GetExecutionState().GetManagedResourceContainerLock());
	ensure(!bAreResourcesInaccessible);

	for (TObjectPtr<UPCGManagedResource>& GeneratedResource : GeneratedResources)
	{
		if (GeneratedResource)
		{
			// Avoid changing transient state when switching to preview mode on marked as transient resources.
			// When serializing a component we need its marked as transient resources to remain unchanged so they get serialized properly.
			if (NewEditingMode == EPCGEditorDirtyMode::Preview && GeneratedResource->IsMarkedTransientOnLoad())
			{
				continue;
			}

			GeneratedResource->ChangeTransientState(NewEditingMode);
			bShouldMarkDirty = true;
		}
	}

	// If switching from preview mode to normal or preview-on-load,
	// we must materialize any kind of change we've done on the packages that had a different behavior on load (e.g. actor packages)
	if (NewEditingMode != EPCGEditorDirtyMode::Preview)
	{
		bShouldMarkDirty |= DeletePreviewResources();
	}

	return bShouldMarkDirty;
}

bool FPCGManagedResourceContainer::DeletePreviewResources()
{
	bool bResourceWasReleased = false;

	TSet<TSoftObjectPtr<AActor>> ActorsToDelete;
	// Make sure to release fully the resources that were loaded
	for (TObjectPtr<UPCGManagedResource> ResourceToRelease : LoadedPreviewResources)
	{
		if (!GeneratedResources.Contains(ResourceToRelease))
		{
			// Changing the transient state will clear the "marked transient on load" flag
			ResourceToRelease->ChangeTransientState(EPCGEditorDirtyMode::Normal);
			ResourceToRelease->Release(/*bHardRelease=*/true, ActorsToDelete);
			bResourceWasReleased = true;
		}

		// Either this resource was released in the previous code block or prior to calling DeletePreviewResources its transient state was changed back to normal
		ensure(!ResourceToRelease->IsMarkedTransientOnLoad());
	}

	LoadedPreviewResources.Empty();

	if (!ActorsToDelete.IsEmpty())
	{
		UPCGActorHelpers::DeleteActors(Owner->GetExecutionState().GetWorld(), ActorsToDelete.Array());
	}

	return bResourceWasReleased;
}

void FPCGManagedResourceContainer::BeginPreviewSave(TArray<TObjectPtr<UPCGManagedResource>>& OutGeneratedCopy)
{
	OutGeneratedCopy = GeneratedResources;
	GeneratedResources = LoadedPreviewResources;
}

void FPCGManagedResourceContainer::EndPreviewSave(const TArray<TObjectPtr<UPCGManagedResource>>& InGeneratedCopy)
{
	GeneratedResources = InGeneratedCopy;
}

#endif // WITH_EDITOR

void FPCGManagedResourceContainer::EndPlay()
{
	if (ensure(!bAreResourcesInaccessible))
	{
		PCG::TScopeLock ResourcesLock(Owner->GetExecutionState().GetManagedResourceContainerLock());

		for (int32 ResourceIndex = GeneratedResources.Num() - 1; ResourceIndex >= 0; --ResourceIndex)
		{
			if (!GeneratedResources[ResourceIndex])
			{
				// Remove null entries.
				GeneratedResources.RemoveAtSwap(ResourceIndex);
			}
			else if (GeneratedResources[ResourceIndex]->ReleaseOnTeardown())
			{
				if (GeneratedResources[ResourceIndex])
				{
					TSet<TSoftObjectPtr<AActor>> ActorsToDelete;
					GeneratedResources[ResourceIndex]->Release(/*bHardRelease=*/true, ActorsToDelete);

					// Don't support deleting actors during teardown.
					ensure(ActorsToDelete.IsEmpty());
				}

				GeneratedResources.RemoveAtSwap(ResourceIndex);
			}
		}
	}
}

TSharedPtr<FPCGManagedResourceContainer::FCleanupTask> FPCGManagedResourceContainer::CreateCleanupTask()
{
	TSharedPtr<FCleanupTask> CleanupTask = MakeShared<FCleanupTask>();
	CleanupTask->WeakExecutionSource = Owner;

	return CleanupTask;
}

void FPCGManagedResourceContainer::FCleanupTask::Abort()
{
	// If the component is not valid anymore, just early out
	if (!WeakExecutionSource.IsValid())
	{
		return;
	}

	FPCGManagedResourceContainer* Container = WeakExecutionSource->GetExecutionState().GetManagedResourceContainer();
	if (Container)
	{
		PCG::TScopeLock ContainerLock(WeakExecutionSource->GetExecutionState().GetManagedResourceContainerLock());
		Container->bAreResourcesInaccessible = false;
	}
}

bool FPCGManagedResourceContainer::FCleanupTask::Execute(bool bReleaseManagedResources)
{
	IPCGGraphExecutionSource* ExecutionSource = WeakExecutionSource.Get();
	if (!ExecutionSource)
	{
		return true;
	}

	FPCGManagedResourceContainer* Container = ExecutionSource->GetExecutionState().GetManagedResourceContainer();
	if (!Container)
	{
		return true;
	}

	PCG::TScopeLock ContainerLock(ExecutionSource->GetExecutionState().GetManagedResourceContainerLock());

	// Safeguard to track illegal modifications of the generated resources array while doing cleanup
	if (bIsFirstIteration)
	{
		ensure(!Container->bAreResourcesInaccessible);
		Container->bAreResourcesInaccessible = true;
		ResourceIndex = Container->GeneratedResources.Num() - 1;
		bIsFirstIteration = false;
		AddResources(WeakExecutionSource.Get(), Container->GeneratedResources);
	}

	// Going backward
	if (ResourceIndex >= 0)
	{
		UPCGManagedResource* Resource = Container->GeneratedResources[ResourceIndex];

		if (!Resource)
		{
			UE_LOG(LogPCG, Error, TEXT("[FPCGManagedResourceContainer::FCleanupTask::Execute] Null generated resource encountered on execution source \"%s\"."), *ExecutionSource->GetExecutionState().GetDebugName());
		}

		PCGGeneratedResourcesLogging::LogCreateCleanupTaskResource(WeakExecutionSource.Get(), Resource);

		if (!Resource || Resource->Release(bReleaseManagedResources, ActorsToDelete))
		{
#if WITH_EDITOR
			if (Resource && !Resource->IsMarkedTransientOnLoad())
			{
				Resource->Rename(nullptr, GetTransientPackage(), REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional);
			}
#endif

			Container->GeneratedResources.RemoveAtSwap(ResourceIndex);
		}

		ResourceIndex--;

		// Returning false means the task is not over
		return false;
	}
	else
	{
		Container->bAreResourcesInaccessible = false;
	}

	TSet<FName> DeletedActorFolders;

	if (UWorld* World = ExecutionSource->GetExecutionState().GetWorld())
	{
		const TArray<TSoftObjectPtr<AActor>> ActorsToDeleteSoft = ActorsToDelete.Array();

#if WITH_EDITOR
		for (const TSoftObjectPtr<AActor>& Actor : ActorsToDelete)
		{
			if (Actor.IsValid())
			{
				FName ActorFolderPath = Actor->GetFolderPath();
				if (ActorFolderPath != NAME_None)
				{
					DeletedActorFolders.Add(ActorFolderPath);
				}
			}
		}
#endif

		UPCGActorHelpers::DeleteActors(World, ActorsToDeleteSoft);
	}

#if WITH_EDITOR
	if (UWorld* ThisWorld = ExecutionSource->GetExecutionState().GetWorld(); ThisWorld && GEditor) // FActorFolders require the editor
	{
		for (FName FolderPath : DeletedActorFolders)
		{
			FFolder GeneratedFolder(FFolder::GetWorldRootFolder(ThisWorld).GetRootObject(), FolderPath);
			const bool bFolderExists = GeneratedFolder.IsValid() && FActorFolders::Get().ContainsFolder(*ThisWorld, GeneratedFolder);
			bool bFoundActors = false;

			if (bFolderExists)
			{
				TSet<FName> Folders{ GeneratedFolder.GetPath() };
				FActorFolders::ForEachActorInFolders(*ThisWorld, Folders, [&bFoundActors](AActor* InActor)
				{
					if (InActor)
					{
						bFoundActors = true;
						return false;
					}
					else
					{
						return true;
					}
				});
			}

			if (bFolderExists && !bFoundActors)
			{
				// Delete all subfolders
				TArray<FFolder> SubfoldersToDelete;
				FActorFolders::Get().ForEachFolder(*ThisWorld, [&GeneratedFolder, &SubfoldersToDelete](const FFolder& InFolder)
				{
					if (InFolder.IsChildOf(GeneratedFolder))
					{
						SubfoldersToDelete.Add(InFolder);
					}
					
					return true;
				});

				for (const FFolder& FolderToDelete : SubfoldersToDelete) //-V1078
				{
					FActorFolders::Get().DeleteFolder(*ThisWorld, FolderToDelete);
				}

				// Finally, delete folder
				FActorFolders::Get().DeleteFolder(*ThisWorld, GeneratedFolder);
			}
		}
	}
#endif

	PCGGeneratedResourcesLogging::LogCreateCleanupTaskFinished(ExecutionSource, &Container->GeneratedResources);

	return true;
}