// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "WaterZoneInterface.generated.h"

class IWaterBodyInterface;
class UTextureRenderTarget2DArray;
class UWaterMeshComponent;

enum class EWaterZoneRebuildFlags
{
	None = 0,
	UpdateWaterInfoTexture = (1 << 0),
	UpdateWaterMesh = (1 << 1),
	All = (~0),
};
ENUM_CLASS_FLAGS(EWaterZoneRebuildFlags);

UINTERFACE(MinimalAPI)
class UWaterZoneInterface : public UInterface
{
	GENERATED_BODY()
};

/**
 * Interface representing a water zone within the Water plugin.
 */
class IWaterZoneInterface
{
	GENERATED_BODY()

public:
	/** Returns true when this zone is registered and ready for rendering and queries. */
	virtual bool IsWaterZoneRegistered() const = 0;

	/** Returns the water mesh component responsible for rendering this zone's water surface. */
	virtual UWaterMeshComponent* GetWaterMeshComponent() = 0;

	/** Mark aspects of the water zone for rebuild within a given region; an invalid region marks the entire zone. */
	virtual void MarkForRebuild(EWaterZoneRebuildFlags Flags, const FBox2D& RebuildRegion, const UObject* DebugRequestingObject = nullptr) = 0;

	/** Mark aspects of the water zone for rebuild across the entire zone. */
	void MarkForRebuild(EWaterZoneRebuildFlags Flags, const UObject* DebugRequestingObject = nullptr) { MarkForRebuild(Flags, FBox2D(ForceInitToZero), DebugRequestingObject); }

	/** Per frame work such as triggering deferred rebuilds of baked info. */
	virtual void Update() = 0;

	/** Iterates over each valid water body owned by this zone; return false from Predicate to stop early. */
	virtual void ForEachWaterBody(TFunctionRef<bool(IWaterBodyInterface*)> Predicate) const = 0;

	/** Registers a water body with this zone. */
	virtual void AddWaterBody(IWaterBodyInterface* WaterBody) = 0;

	/** Unregisters a water body from this zone. */
	virtual void RemoveWaterBody(IWaterBodyInterface* WaterBody) = 0;

	/** Returns the world-space 3D bounds covered by this water zone. */
	virtual FBox GetZoneBounds() const = 0;

	/** Returns the world-space 2D bounds covered by this water zone. */
	virtual FBox2D GetZoneBounds2D() const { const FBox Bounds = GetZoneBounds(); return FBox2D(FVector2D(Bounds.Min), FVector2D(Bounds.Max)); }

	/** Returns the world-space center location of this water zone. */
	FVector GetWaterZoneLocation() const { return GetZoneBounds().GetCenter(); }

	/** Returns the active world-space extent covered by the water info capture and mesh. */
	virtual FVector GetDynamicWaterInfoExtent() const = 0;

	/** Returns the blur radius applied to velocity in the water info texture. */
	virtual uint32 GetVelocityBlurRadius() const = 0;

	/** Returns true if local-only per-view sliding tessellation is enabled for this zone. */
	virtual bool IsLocalOnlyTessellationEnabled() const = 0;

	/** Returns the min/max water surface Z range encoded in the water info texture. */
	virtual FVector2f GetWaterHeightExtents() const = 0;

	/** Returns the minimum ground Z encoded in the water info texture. */
	virtual float GetGroundZMin() const = 0;

	/** Returns the overlap priority used to select between overlapping water zones. */
	virtual int32 GetOverlapPriority() const = 0;

	/** Returns the unique index assigned to this zone by FWaterBodyManager. */
	virtual int32 GetWaterZoneIndex() const = 0;

	/** Returns the per-view water info render target array for this zone. */
	virtual UTextureRenderTarget2DArray* GetWaterInfoTextureArray() const = 0;

	/** Sets the number of view slices required in the water info render target array. */
	virtual void SetWaterInfoTextureArrayNumSlices(int32 NumSlices) = 0;
};
