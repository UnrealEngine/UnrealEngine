// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ConvexVolume.h"
#include "UObject/Interface.h"

#include "PCGGenSourceBase.generated.h"

UINTERFACE(BlueprintType)
class PCG_API UPCGGenSourceBase : public UInterface
{
	GENERATED_BODY()
};

/**
 * A PCG Generation Source represents an object in the world that provokes nearby 
 * PCG Components to generate through the Runtime Generation Scheduler.
 */
class PCG_API IPCGGenSourceBase
{
	GENERATED_BODY()

public:
	/** Update the generation source so that it can cache data that is queried often (e.g. view frustum). Should be called every tick on any active generation sources. */
	virtual void Tick() {}

	/** Returns the world space position of this gen source. */
	virtual TOptional<FVector> GetPosition() const PURE_VIRTUAL(UPCGGenSourceBase::GetPosition, return TOptional<FVector>(););

	/** Returns the normalized forward vector of this gen source. */
	virtual TOptional<FVector> GetDirection() const PURE_VIRTUAL(UPCGGenSourceBase::GetDirection, return TOptional<FVector>(););

	/** Returns the view frustum of this gen source. */
	virtual TOptional<FConvexVolume> GetViewFrustum(bool bIs2DGrid) const { return TOptional<FConvexVolume>(); }
};
