// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/**
 * WorldPartitionLevelStreamingDynamic
 *
 * Dynamically controlled world partition level streaming implementation.
 *
 */

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPtr.h"
#include "Engine/LevelStreaming.h"
#include "Engine/LevelStreamingDynamic.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionRuntimeLevelStreamingCell.h"
#if WITH_EDITOR
#include "WorldPartition/WorldPartitionLevelHelper.h"
#endif
#include "WorldPartitionLevelStreamingDynamic.generated.h"

UCLASS(NotPlaceable, NotBlueprintable, HideDropdown, MinimalAPI)
class UWorldPartitionLevelStreamingDynamic : public ULevelStreamingDynamic
{
	GENERATED_UCLASS_BODY()

	ENGINE_API void Load();
	ENGINE_API void Unload();
	ENGINE_API void Activate();
	ENGINE_API void Deactivate();
	ENGINE_API virtual UWorld* GetStreamingWorld() const override;
	void SetShouldBeAlwaysLoaded(bool bInShouldBeAlwaysLoaded) { bShouldBeAlwaysLoaded = bInShouldBeAlwaysLoaded; }
	const UWorldPartitionRuntimeCell* GetWorldPartitionRuntimeCell() const { return StreamingCell.Get(); }

	virtual bool ShouldBeAlwaysLoaded() const override { return bShouldBeAlwaysLoaded; }
	ENGINE_API virtual bool ShouldBlockOnUnload() const override;
	virtual bool ShouldRequireFullVisibilityToRender() const override { return true; }
	ENGINE_API virtual bool RequestVisibilityChange(bool bVisible) override;
	virtual const IWorldPartitionCell* GetWorldPartitionCell() const override { return GetWorldPartitionRuntimeCell(); }

#if !WITH_EDITOR
	ENGINE_API virtual void PostLoad() override;
#endif

	ENGINE_API void Initialize(const UWorldPartitionRuntimeLevelStreamingCell& InCell);
	ENGINE_API void SetLevelTransform(const FTransform& InLevelTransform);
	const FSoftObjectPath& GetOuterWorldPartition() const { return OuterWorldPartition.ToSoftObjectPath(); }

	virtual bool CanReplicateStreamingStatus() const override { return false; }

#if WITH_EDITOR
	// Override ULevelStreaming
	ENGINE_API virtual bool RequestLevel(UWorld* PersistentWorld, bool bAllowLevelLoadRequests, EReqLevelBlock BlockPolicy) override;
	ENGINE_API virtual void BeginDestroy() override;
	ENGINE_API virtual TOptional<FFolder::FRootObject> GetFolderRootObject() const override;

	bool GetLoadSucceeded() const { return bLoadSucceeded; }

	void SetShouldPerformStandardLevelLoading(bool bInShouldPerformStandardLevelLoading) { bShouldPerformStandardLevelLoading = bInShouldPerformStandardLevelLoading; }

	UE_DEPRECATED(5.7, "LoadInEditor() is no longer supported and will be removed in a future version.")
	static ENGINE_API UWorldPartitionLevelStreamingDynamic* LoadInEditor(UWorld* World, FName LevelStreamingName, const TArray<FWorldPartitionRuntimeCellObjectMapping>& InPackages);

	UE_DEPRECATED(5.7, "UnloadFromEditor() is no longer supported and will be removed in a future version.")
	static ENGINE_API void UnloadFromEditor(UWorldPartitionLevelStreamingDynamic* InLevelStreaming);

	const TArray<FWorldPartitionRuntimeCellObjectMapping>& GetChildPackages() const { return ChildPackages; };

	/**
	 * Broadcast once the actors of a cell's runtime level have been loaded, before the runtime level is finalized (PIE fixup, cell
	 * transformers, SetLoadedLevel). Listeners can inspect the runtime level's actors and call AddFinalizeBlocker() to hold the finalization.
	 * Only broadcast for levels loaded through this class' runtime level emulation (editor builds: PIE, or -game on uncooked data).
	 */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnPreFinalizeRuntimeLevel, UWorldPartitionLevelStreamingDynamic& /*LevelStreaming*/, ULevel& /*RuntimeLevel*/);
	static ENGINE_API FOnPreFinalizeRuntimeLevel OnPreFinalizeRuntimeLevel;

	/**
	 * Holds the runtime level back from being finalized until the matching RemoveFinalizeBlocker(), so systems can finish work on its
	 * content first. While held, the level streaming stays in the Loading state.
	 * Blocking flushes (e.g. FlushLevelStreaming) don't (yet) wait for blockers.
	 * @return true if the blocker was added, false if the blocker failed to be added (e.g. it is already finalized).
	 */
	ENGINE_API bool AddFinalizeBlocker();

	/** Releases a blocker added by AddFinalizeBlocker(). Finalizes the runtime level right away once the last blocker is released. */
	ENGINE_API void RemoveFinalizeBlocker();

	/** @return true while the loaded runtime level is waiting on finalize blockers. */
	bool IsFinalizeBlocked() const { return bFinalizeRuntimeLevelPending; }

private:
	ENGINE_API void CreateRuntimeLevel();
	ENGINE_API bool IssueLoadRequests();
	ENGINE_API void FinalizeRuntimeLevel();
	/** Finalizes the runtime level if its actors are loaded and no finalize blocker is outstanding. */
	void TryFinalizeRuntimeLevel();
	void OnWorldCleanup(UWorld* InWorld, bool bInSessionEnded, bool bInCleanupResources);
	ENGINE_API void OnCleanupLevel();
	virtual void OnCurrentStateChanged(ELevelStreamingState InPrevState, ELevelStreamingState InNewState) override;

	ENGINE_API void Initialize(UWorld* OuterWorld, const TArray<FWorldPartitionRuntimeCellObjectMapping>& InPackages);

	FName OriginalLevelPackageName;
	TArray<FWorldPartitionRuntimeCellObjectMapping> ChildPackages;
	TArray<FWorldPartitionRuntimeCellObjectMapping> ChildPackagesToLoad;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	TObjectPtr<ULevel> RuntimeLevel;
#endif

	FDelegateHandle OnCleanupLevelDelegateHandle;
	bool bLoadRequestInProgress;
	bool bLoadSucceeded;
	/** Actors of the runtime level are loaded but FinalizeRuntimeLevel() is held by finalize blockers. */
	bool bFinalizeRuntimeLevelPending = false;
	/** Finalize blockers were dropped at world cleanup: ignore their owners' RemoveFinalizeBlocker() calls, and refuse new blockers. */
	bool bFinalizeBlockersDropped = false;
	int32 FinalizeBlockerCount = 0;
	FDelegateHandle OnWorldCleanupDelegateHandle;
	FWorldPartitionLevelHelper::FPackageReferencer PackageReferencer;
#endif

private:
	ENGINE_API void UpdateShouldSkipMakingVisibilityTransactionRequest();
	ENGINE_API bool CanChangeVisibility(bool bMakeVisible) const;

	UPROPERTY()
	bool bShouldBeAlwaysLoaded;

	bool bHasSetLevelTransform;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	bool bShouldPerformStandardLevelLoading;

	UPROPERTY()
	TObjectPtr<UActorContainer> UnsavedActorsContainer;
#endif

	UPROPERTY()
	TWeakObjectPtr<const UWorldPartitionRuntimeLevelStreamingCell> StreamingCell;

	UPROPERTY()
	TSoftObjectPtr<UWorldPartition> OuterWorldPartition;
};
