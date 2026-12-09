// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "EngineDefines.h"
#include "Engine/EngineBaseTypes.h"
#include "EntityStreamingFwd.h"
#include "Streaming/EntityStreamingCellInstance.h"

#if WITH_EDITOR
#include "WorldCookPackageSplitter.h"
#endif

class UEntityStreamingAssetUserData;

/**
 * IEntityStreamingContainerInterface
 */
class IEntityStreamingContainerInterface
{
public:
	IEntityStreamingContainerInterface(UEntityStreamingAssetUserData* InEntityStreamingAssetUserData);
	virtual ~IEntityStreamingContainerInterface() = default;

	virtual void AddReferencedObjects(FReferenceCollector& Collector);

#if UE_ENABLE_DEBUG_DRAWING
	virtual void DebugDraw() = 0;
#endif // UE_ENABLE_DEBUG_DRAWING

	struct FStreamContext
	{
		FVector Location;
		FRotator Rotation;
		FVector Velocity;
		double Radius;
		bool bInit;
	};

	struct FUpdateStreamingStateContext
	{
		const ENetMode NetMode;
		const double DeltaSeconds = 0.0;
		const TArrayView<FStreamContext> StreamContexts;
	};

	struct FSpatialDesc
	{
		FBox LocalBounds;
		FTransform LocalToWorld;
	};

	void GetSpatialDesc(FSpatialDesc& OutSpatialDesc) const;
	bool IsActive() const;

	virtual void InitStreaming(EStreamingGenerationType InType) = 0;
	virtual void UpdateStreaming(const FUpdateStreamingStateContext& InContext);
	virtual void GatherIntersectingCells(uint32 InUpdateStreamingTaskFrame, TSet<FStreamingCellInstance*>& InOutUnloadedIntersectingSet, TSet<FStreamingCellInstance*>& InOutInitializedNonIntersectingSet) = 0;
	virtual bool CanLoadCellInstance(const FStreamingCellInstance& InStreamingCellInstance) const = 0;
	virtual bool CanUninitCellInstance(const FStreamingCellInstance& InStreamingCellInstance) const = 0;

	/** True when the last gather found a spatial cell that is not unloaded. A cell that starts loading keeps the container active until the next gather. */
	virtual bool HasStreamedCells() const = 0;

	/**
	 * True when the container has to be gathered wherever the sources are, because a streaming filter state changed since its last gather
	 * (or it has filters and was never gathered): a cell follows its filters whatever the distance.
	 */
	virtual bool HasPendingFilterChange() const { return false; }

	/**
	 * Adds the cells the state machine or the async loader still refers to: the ones that are neither unloaded nor initialized.
	 * Game thread, with no streaming update task running.
	 */
	virtual void GetCellsInTransit(TArray<FStreamingCellInstance*>& OutCells) = 0;

#if WITH_EDITOR
	TArray<TObjectPtr<UObject>> Entities;
#endif

protected:
	ULevel* Level;
	FBox LocalBounds;
	FTransform WorldToLocal;
	TArray<FStreamContext> LocalStreamContexts;
	UEntityStreamingAssetUserData* EntityStreamingAssetUserData;
};