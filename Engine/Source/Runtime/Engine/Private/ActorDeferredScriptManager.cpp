// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ActorDeferredScriptManager.h"
#include "GameFramework/Actor.h"
#include "StaticMeshCompiler.h"

#if WITH_EDITOR

#include "AsyncCompilationHelpers.h"
#include "AssetCompilingManager.h"
#include "Engine/Level.h"
#include "Templates/GuardValueAccessors.h"
#include "Engine/StaticMesh.h"
#include "Logging/LogMacros.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "Engine/World.h"

#define LOCTEXT_NAMESPACE "ActorDeferredScriptManager"

DEFINE_LOG_CATEGORY_STATIC(LogActorDeferredScriptManager, Log, All);

FActorDeferredScriptManager& FActorDeferredScriptManager::Get()
{
	static FActorDeferredScriptManager Singleton;
	return Singleton;
}

void FActorDeferredScriptManager::Shutdown()
{
	if (OnAssetChangeDelegateHandle.IsValid())
	{
		FAssetCompilingManager::Get().OnAssetPostCompileEvent().Remove(OnAssetChangeDelegateHandle);
		OnAssetChangeDelegateHandle.Reset();
	}

	if (OnWorldCleanupDelegateHandle.IsValid())
	{
		FWorldDelegates::OnWorldCleanup.Remove(OnWorldCleanupDelegateHandle);
		OnWorldCleanupDelegateHandle.Reset();
	}
}

FActorDeferredScriptManager::FActorDeferredScriptManager()
	: Notification(MakeUnique<FAsyncCompilationNotification>(GetAssetNameFormat()))
{
	OnWorldCleanupDelegateHandle = FWorldDelegates::OnWorldCleanup.AddRaw(this, &FActorDeferredScriptManager::OnWorldCleanup);
}

FName FActorDeferredScriptManager::GetStaticAssetTypeName()
{
	return TEXT("UE-ActorConstructionScripts");
}

void FActorDeferredScriptManager::OnWorldCleanup(class UWorld* InWorld, bool bInSessionEnded, bool bInCleanupResources)
{
	int32 RemovedCount = 
		PendingConstructionScriptActors.RemoveAll(
			[InWorld](TWeakObjectPtr<AActor>& InActor)
			{
				AActor* Actor = InActor.Get();
				if (Actor == nullptr)
				{
					UE_LOGF(LogActorDeferredScriptManager, VeryVerbose, "Removed an actor from deferred construction script because its not valid anymore");
					return true;
				}
				else if (Actor->GetWorld() == InWorld)
				{
					UE_LOGF(LogActorDeferredScriptManager, VeryVerbose, "Removed %ls from deferred construction script because its world is being cleaned up", *InActor->GetPathName());
					return true;
				}

				return false;
			}
		);

	if (RemovedCount > 0)
	{
		// Whenever an actor is removed, reset the count so we go over all actors on next ProcessAsyncTasks
		NumLeftToProcess = PendingConstructionScriptActors.Num();

		UpdateCompilationNotification();
	}
}

void FActorDeferredScriptManager::AddActor(AActor* InActor)
{
	UE_LOGF(LogActorDeferredScriptManager, VeryVerbose, "Adding actor %ls for deferred construction script", *InActor->GetPathName());

	PendingConstructionScriptActors.Add(InActor);

	// Whenever an actor is added, reset the count so we go over all actors on next ProcessAsyncTasks
	NumLeftToProcess = PendingConstructionScriptActors.Num();

	UpdateCompilationNotification();
}

FName FActorDeferredScriptManager::GetAssetTypeName() const
{
	return GetStaticAssetTypeName();
}

FTextFormat FActorDeferredScriptManager::GetAssetNameFormat() const
{
	return LOCTEXT("ScriptNameFormat", "{0}|plural(one=Construction Script,other=Construction Scripts)");
}

TArrayView<FName> FActorDeferredScriptManager::GetDependentTypeNames() const
{
	static FName DependentTypeNames[] =
	{
		// Construction scripts needs to wait until static meshes are done prior to running
		FStaticMeshCompilingManager::GetStaticAssetTypeName()
	};
	return TArrayView<FName>(DependentTypeNames);
}

int32 FActorDeferredScriptManager::GetNumRemainingAssets() const
{
	return PendingConstructionScriptActors.Num();
}

void FActorDeferredScriptManager::OnAssetPostCompile(const TArray<FAssetCompileData>& CompiledAssets)
{
	if (!PendingConstructionScriptActors.IsEmpty())
	{
		for (const FAssetCompileData& CompileData : CompiledAssets)
		{
			if (UObject* Object = CompileData.Asset.Get())
			{
				if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(Object))
				{
					// Whenever a static mesh finish compiling, process everything again
					NumLeftToProcess = PendingConstructionScriptActors.Num();
					break;
				}
			}
		}
	}
}

void FActorDeferredScriptManager::EnsureEventRegistered()
{
	if (!OnAssetChangeDelegateHandle.IsValid())
	{
		OnAssetChangeDelegateHandle = FAssetCompilingManager::Get().OnAssetPostCompileEvent().AddRaw(this, &FActorDeferredScriptManager::OnAssetPostCompile);
	}
}

void FActorDeferredScriptManager::ProcessAsyncTasks(bool bLimitExecutionTime)
{
	if (PendingConstructionScriptActors.IsEmpty())
	{
		return;
	}

	EnsureEventRegistered();

	const bool bIsStaticMeshesCompiling = FStaticMeshCompilingManager::Get().GetNumRemainingMeshes() > 0;

	// If this happens, it means OnAssetPostCompile didn't do it's job... better safe than sorry
	if (NumLeftToProcess == 0 && !bIsStaticMeshesCompiling)
	{
		NumLeftToProcess = PendingConstructionScriptActors.Num();
	}

	if (NumLeftToProcess > 0)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FActorDeferredScriptManager::ProcessAsyncTasks);

		// Cache outers result to reduce cost
		TMap<ULevel*, bool> LevelToCompilationLeft;
		auto DoesLevelHaveCompilationLeft =
			[&LevelToCompilationLeft](ULevel* Level)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(DoesLevelHaveCompilationLeft);

				if (bool* bLevelHasCompilationLeft = LevelToCompilationLeft.Find(Level))
				{
					return *bLevelHasCompilationLeft;
				}

				bool bLevelHasCompilationLeft = Level->HasStaticMeshCompilationPending();
				LevelToCompilationLeft.Add(Level, bLevelHasCompilationLeft);
				return bLevelHasCompilationLeft;
			};

		double TickStartTime = FPlatformTime::Seconds();
		const double MaxSecondsPerFrame = 0.016;

		// Since this deferred run of construction script was supposed to be done during level load
		// temporarily set the global flag to prevent dirtying the level package.
		TGuardValueAccessors<bool> IsEditorLoadingPackageGuard(UE::GetIsEditorLoadingPackage, UE::SetIsEditorLoadingPackage, true);

		UPackage* EnteredPackage = nullptr;
		FAssetCompilingManager::FPackageScopeEvent& OnPackageScopeEvent = FAssetCompilingManager::Get().OnPackageScopeEvent();

		// Rerunning a construction script respawns the actor's child actors at the end of the level's actor array, so
		// the order these scripts run in becomes the order of those actors in the level. Every pass therefore walks
		// the pending actors from the start, in the order they were deferred, which is the order the level runs them
		// in when nothing is compiling, and removes each processed entry without disturbing the order of the rest. A
		// pass that runs out of time leaves the remaining entries for the next pass to walk again from the start.
		UE_LOGF(LogActorDeferredScriptManager, VeryVerbose, "Starting to process %d pending actors", PendingConstructionScriptActors.Num());

		bool bExaminedAllPending = true;
		int32 CurrentIndex = 0;
		while (CurrentIndex < PendingConstructionScriptActors.Num())
		{
			const bool bHasTimeLeft = bLimitExecutionTime ? ((FPlatformTime::Seconds() - TickStartTime) < MaxSecondsPerFrame) : true;
			if (!bHasTimeLeft)
			{
				UE_LOGF(LogActorDeferredScriptManager, VeryVerbose, "No time left, %d actors still pending", PendingConstructionScriptActors.Num() - CurrentIndex);
				bExaminedAllPending = false;
				break;
			}

			if (AActor* Actor = PendingConstructionScriptActors[CurrentIndex].Get(); Actor && Actor->GetWorld())
			{
				UE_LOGF(LogActorDeferredScriptManager, VeryVerbose, "Processing index %d (%ls)", CurrentIndex, *Actor->GetPathName());

				// Don't do this costly step if we know there is no more meshes compiling
				if (bIsStaticMeshesCompiling)
				{
					if (ULevel* Level = Actor->GetLevel())
					{
						if (DoesLevelHaveCompilationLeft(Level))
						{
							// Do not rerun construction scripts until all the meshes in the level have finished compiling
							UE_LOGF(LogActorDeferredScriptManager, VeryVerbose, "Skipping index %d (%ls) because it's level outer still has static meshes compilation pending", CurrentIndex, *Actor->GetPathName());
							++CurrentIndex;
							continue;
						}
					}
				}

				UE_LOGF(LogActorDeferredScriptManager, VeryVerbose, "Rerunning construction script for index %d (%ls)", CurrentIndex, *Actor->GetPathName());

				UPackage* Package = Actor->GetPackage();
				if (Package != EnteredPackage)
				{
					if (EnteredPackage)
					{
						OnPackageScopeEvent.Broadcast(EnteredPackage, false /* bEnter */);
					}
					EnteredPackage = Package;
					if (EnteredPackage)
					{
						OnPackageScopeEvent.Broadcast(EnteredPackage, true /* bEnter */);
					}
				}

				// Temporarily do not consider actor as initialized if they were when running deferred construction scripts
				FGuardValue_Bitfield(Actor->bActorInitialized, false);
				Actor->RerunConstructionScripts();
			}
			else
			{
				UE_LOGF(LogActorDeferredScriptManager, VeryVerbose, "Removing index %d because its actor is not valid anymore", CurrentIndex);
			}

			// Reduce reallocations by only shrinking when removing last item
			const EAllowShrinking AllowShrinking = (PendingConstructionScriptActors.Num() == 1) ? EAllowShrinking::Yes : EAllowShrinking::No;
			UE_LOGF(LogActorDeferredScriptManager, VeryVerbose, "Removing index %d", CurrentIndex);
			// The entry after the removed one shifts into this index and is examined next.
			PendingConstructionScriptActors.RemoveAt(CurrentIndex, 1, AllowShrinking);

			if (PendingConstructionScriptActors.IsEmpty())
			{
				UE_LOGF(LogActorDeferredScriptManager, VeryVerbose, "Finished processing construction scripts");
			}
		}

		// Nothing is owed until an actor is added or a static mesh finishes compiling, unless this pass ran out of time.
		NumLeftToProcess = bExaminedAllPending ? 0 : PendingConstructionScriptActors.Num();
		if (EnteredPackage)
		{
			OnPackageScopeEvent.Broadcast(EnteredPackage, false /* bEnter */);
		}
	}

	UpdateCompilationNotification();
}

TRACE_DECLARE_INT_COUNTER(QueuedConstructionScripts, TEXT("AsyncCompilation/QueuedConstructionScripts"));
void FActorDeferredScriptManager::UpdateCompilationNotification()
{
	TRACE_COUNTER_SET(QueuedConstructionScripts, GetNumRemainingAssets());
	Notification->Update(GetNumRemainingAssets());
}

#undef LOCTEXT_NAMESPACE

#endif // #if WITH_EDITOR
