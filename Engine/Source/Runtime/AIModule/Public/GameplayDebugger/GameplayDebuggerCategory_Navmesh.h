// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if WITH_GAMEPLAY_DEBUGGER_MENU
#include "GameplayDebuggerCategory.h"
#include "NavMesh/NavMeshRenderingComponent.h"

class APlayerController;
class UNavigationSystemV1;

class FGameplayDebuggerCategory_Navmesh : public FGameplayDebuggerCategory
{
public:
	AIMODULE_API FGameplayDebuggerCategory_Navmesh();

	AIMODULE_API virtual void CollectData(APlayerController* OwnerPC, AActor* DebugActor) override;
	AIMODULE_API virtual void DrawData(APlayerController* OwnerPC, FGameplayDebuggerCanvasContext& CanvasContext) override;
	AIMODULE_API virtual FDebugRenderSceneProxy* CreateDebugSceneProxy(const UPrimitiveComponent* InComponent, FDebugDrawDelegateHelper*& OutDelegateHelper) override;
	AIMODULE_API virtual void OnDataPackReplicated(int32 DataPackId) override;
	AIMODULE_API virtual void DescribeState(TArray<FGameplayDebuggerStateValue>& OutState) const override;

	static TSharedRef<FGameplayDebuggerCategory> MakeInstance();

protected:

	void CycleNavData();
	void CycleActorReference();
	void ToggleLockedReferenceLocation();

	/** Called on the server to collect data for the specified navigation data relative to RefPawn.
	 * RefPawn will be used to define the location where we need to collect the data and then call CollectNavigationData's version that receive a location as parameter. */
	AIMODULE_API virtual void CollectNavigationData(const UNavigationSystemV1* NavSys, const ANavigationData* NavData, const APawn* RefPawn);
	/** Called on the server to collect data for the specified navigation data around a location. */
	AIMODULE_API virtual void CollectNavigationData(const UNavigationSystemV1* NavSys, const ANavigationData* NavData, const FVector& RefLocation);
	AIMODULE_API void RetrieveRelativeTilesToDisplay(TArray<FIntPoint>& OutTileDelta);

	/** Draws the replicated progressive-build / hybrid-invoker tile stats. */
	void DrawAdaptiveBuildStats(FGameplayDebuggerCanvasContext& CanvasContext) const;

	/** Draws the replicated navmesh memory use and tile pool occupancy. */
	void DrawMemoryStats(FGameplayDebuggerCanvasContext& CanvasContext) const;

	/** Everything the server sends the gameplay debugger client about the navmesh under the debug actor: names and lock state, build
	 *  task counts, the progressive-build tile stats (valid when bHasAdaptiveStats), the dtNavMesh memory and pool occupancy (valid when
	 *  bHasMemoryStats), and the flags Serialize packs into one byte. CollectData fills it on the server, DrawData reads it on the client. */
	struct FRepData
	{
		void Serialize(FArchive& Ar);

		FString NavDataName;
		FString NavBuildLockStatusDesc;
		FString SupportedAgents;
		FVector LockedReferenceLocation = FNavigationSystem::InvalidLocation;
		int32 NumDirtyAreas = 0;
		int32 NumSuspendedDirtyAreas = 0;
		int32 NumRunningTasks = 0;
		int32 NumRemainingTasks = 0;

		// Progressive-build / hybrid-invoker tile stats (only valid when bHasAdaptiveStats is set).
		int32 AdaptiveGridTileCount = 0;
		int32 AdaptiveBuiltCount = 0;
		int32 AdaptiveNotBuiltCount = 0;
		int32 AdaptivePendingCount = 0;
		int32 AdaptiveBuildingCount = 0;
		int32 AdaptiveActiveCount = 0;
		int32 AdaptivePassiveCount = 0;
		int32 AdaptiveDeferredDirtyCount = 0;
		int32 AdaptiveReleasesLastRefreshInterval = 0;
		int32 AdaptiveLastComparedCandidateSignificance = -1;
		int32 AdaptiveLastComparedHeldSignificance = -1;
		int32 AdaptiveCoverageSignificanceMargin = 0;
		int32 AdaptiveCoverageTickCount = 0;
		int32 AdaptiveStoppedAtComparisonTickCount = 0;

		// Runtime dtNavMesh memory, in bytes, and pool occupancy in layer slots (only valid when bHasMemoryStats is set).
		uint64 NavMeshPoolBytes = 0;
		uint64 NavMeshTileDataBytes = 0;
		int32 NavMeshTileCount = 0;
		int32 NavMeshMaxTileCount = 0;

		// Serialize packs these into one uint8, so a ninth flag needs that field widened first.
		bool bCanChangeReference = false;
		bool bCanCycleNavigationData = false;
		bool bIsUsingPlayerActor = false;
		bool bReferenceTooFarFromNavData = false;
		bool bIsNavBuildLocked = false;
		bool bIsNavOctreeLocked = false;
		bool bIsNavDataRebuildingSuspended = false;
		bool bHasAdaptiveStats = false;
		bool bAdaptivePreserveTiles = false;
		bool bHasMemoryStats = false;
	};

	FNavMeshSceneProxyData NavmeshRenderData;
	FRepData DataPack;
	
	enum class EActorReferenceMode : uint8
	{
		PlayerActorOnly,
		PlayerActor,
		DebugActor
	};
	EActorReferenceMode ActorReferenceMode = EActorReferenceMode::DebugActor;

	int32 NavDataIndexToDisplay = INDEX_NONE;
	bool bSwitchToNextNavigationData = false;
	TWeakObjectPtr<const APawn> PrevDebugActorReference;
	bool bToggleLockedReferenceLocation = false;
	TOptional<FVector> LockedReferenceLocation;
};

#endif // WITH_GAMEPLAY_DEBUGGER_MENU
