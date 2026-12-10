// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PrimitiveComponentId.h"
#include "WaterBodyTypes.h"
#include "WaterZoneInterface.h"
#include "Templates/ValueOrError.h"
#include "UObject/Interface.h"
#include "WaterBodyInterface.generated.h"

class FStaticMeshRenderData;
class HHitProxy;
class IWaterSpline;
class UMaterialInstanceDynamic;
class UPrimitiveComponent;
class UWaterWavesBase;
enum ETextureRenderTargetFormat : int;
struct FHitResult;
struct FPostProcessVolumeProperties;
struct FWaterBodyHeightmapSettings;
struct FWaterBodyWeightmapSettings;
struct FWaterCurveSettings;

UINTERFACE(MinimalAPI)
class UWaterBodyInterface : public UInterface
{
	GENERATED_BODY()
};

/**
 * Interface representing a water body within the Water plugin.
 */
class IWaterBodyInterface
{
	GENERATED_BODY()

public:
	/** Returns the kind of water body (ocean, lake, river, or transition). */
	virtual EWaterBodyType GetWaterBodyType() const = 0;

	/** Returns the unique index assigned to this water body by FWaterBodyManager. */
	virtual int32 GetWaterBodyIndex() const = 0;

	/** Returns the world-space transform of this water body. */
	virtual FTransform GetWaterBodyTransform() const = 0;

	/** Returns the world-space location of this water body. */
	FVector GetWaterBodyLocation() const { return GetWaterBodyTransform().GetLocation(); }

	/** Returns the world-space bounding box and sphere of this water body. */
	virtual FBoxSphereBounds GetWaterBodyBounds() const = 0;

	/** Returns the water zone currently owning this water body, if any. */
	virtual IWaterZoneInterface* GetWaterZoneInterface() const = 0;

	/** Returns the read-only spline interface describing this water body's shape, if any. */
	virtual const IWaterSpline* GetWaterSplineInterface() const = 0;

	/** Returns true if this water body carves or paints the landscape. */
	virtual bool AffectsLandscape() const = 0;

	/** Returns true if this water body is rendered through the water mesh. */
	virtual bool AffectsWaterMesh() const = 0;

	/** Returns true if this water body contributes to the water info texture. */
	virtual bool AffectsWaterInfo() const = 0;

	/** Returns true if this water body is currently visible for rendering and underwater effects. */
	virtual bool ShouldRenderWaterBody() const = 0;

	/** Returns the priority used to resolve material selection where water bodies overlap. */
	virtual int32 GetOverlapMaterialPriority() const = 0;

	/** Returns the maximum possible wave amplitude for this water body. */
	virtual float GetMaxWaveHeight() const = 0;

	/** Returns the water depth at which wave amplitude reaches full strength. */
	virtual float GetTargetWaveMaskDepth() const = 0;

	/** Returns true if this water body has active waves. */
	virtual bool HasWaves() const = 0;

	/** Returns the wave asset driving this water body, if any. */
	virtual const UWaterWavesBase* GetWaterWavesBase() const = 0;

	/** Returns the constant flow velocity used for non-river water bodies. */
	virtual FVector GetConstantVelocity() const = 0;

	/** Returns the constant surface height used for flat water bodies. */
	virtual float GetConstantSurfaceZ() const = 0;

	/** Returns the constant depth used for flat water bodies. */
	virtual float GetConstantDepth() const = 0;

	/** Returns the dynamic material instance used to render the water surface. */
	virtual UMaterialInstanceDynamic* GetWaterMaterialInstance() = 0;

	/** Returns the dynamic material instance used to render into the water info texture. */
	virtual UMaterialInstanceDynamic* GetWaterInfoMaterialInstance() = 0;

	/** Returns the transition material instance where a river meets a lake, if any. */
	virtual UMaterialInstanceDynamic* GetRiverToLakeTransitionMaterialInstance() { return nullptr; }

	/** Returns the transition material instance where a river meets an ocean, if any. */
	virtual UMaterialInstanceDynamic* GetRiverToOceanTransitionMaterialInstance() { return nullptr; }

	/** Refreshes all dynamic material instances owned by this water body. */
	virtual void UpdateMaterialInstances() = 0;

	/** Updates render visibility based on current settings and CVars. */
	virtual void UpdateVisibility() = 0;

	/** Re-evaluates and updates which water zone owns this water body. */
	virtual void UpdateWaterZones() = 0;

	/** Marks the owning water zone for rebuild, filtering flags by what this water body affects. */
	WATER_API void MarkOwningWaterZoneForRebuild(EWaterZoneRebuildFlags InRebuildFlags, bool bInOnlyWithinWaterBodyBounds = true) const;

	/** Returns true if this water body has an underwater post-process material configured. */
	virtual bool HasUnderwaterPostProcessMaterial() const = 0;

	/** Returns the post-process volume properties used when the camera is underwater in this body. */
	virtual FPostProcessVolumeProperties GetPostProcessProperties() const = 0;

	/** Returns true if surface queries and physics should sample a baked shallow-water simulation. */
	virtual bool UseBakedSimulationForQueriesAndPhysics() const = 0;

	/** Sets a dynamic vertical height offset (such as ocean flood height) on this water body. */
	virtual void SetHeightOffset(float InHeightOffset) {}

	/** Returns the primitive scene ID of this water body's water info mesh. */
	virtual FPrimitiveComponentId GetWaterInfoMeshSceneId() const = 0;

	/** Returns the primitive scene ID of this water body's dilated water info mesh. */
	virtual FPrimitiveComponentId GetDilatedWaterInfoMeshSceneId() const = 0;

	/** Returns render data for the water info static mesh and reports whether it is still compiling. */
	virtual FStaticMeshRenderData* GetWaterInfoMeshRenderData(bool& bOutIsCompiling) const = 0;

	/** Checks whether water info mesh PSOs are still precaching and boosts their priority if so. */
	virtual bool CheckWaterInfoMeshPSOPrecachingAndBoostPriority() const = 0;

	/** Returns collision primitives used for overlap detection and CPU quadtree fallback. */
	virtual TArray<UPrimitiveComponent*> GetCollisionComponents(bool bInOnlyEnabledComponents = true) const { return {}; }

#if WITH_WATER_SELECTION_SUPPORT
	/** Creates an editor viewport hit proxy representing this water body. */
	virtual HHitProxy* CreateWaterBodyHitProxy() const { return nullptr; }

	/** Returns true if this water body is currently selected in the editor. */
	virtual bool IsWaterBodySelected() const { return false; }
#endif // WITH_WATER_SELECTION_SUPPORT

#if WITH_EDITOR
	/** Returns true if this water body should render with editor selection highlighting. */
	virtual bool ShouldRenderWaterBodySelected() const { return false; }

	/** Returns the shape dilation distance used when compositing landscape brush textures. */
	virtual float GetShapeDilation() const { return 4096.0f; }

	/** Returns the falloff curve settings used to carve landscape around this water body. */
	virtual const FWaterCurveSettings& GetWaterCurveSettings() const = 0;

	/** Returns the landscape heightmap carving settings for this water body. */
	virtual const FWaterBodyHeightmapSettings& GetWaterHeightmapSettings() const = 0;

	/** Returns the landscape weightmap painting settings for this water body. */
	virtual const TMap<FName, FWaterBodyWeightmapSettings>& GetLayerWeightmapSettings() const = 0;

	/** Returns the render target format required to render this water body into the landscape brush. */
	WATER_API virtual ETextureRenderTargetFormat GetBrushRenderTargetFormat() const;

	/** Collects UObject assets this water body depends on when rendering its landscape brush. */
	virtual void GetBrushRenderDependencies(TSet<UObject*>& OutDependencies) const {}

	/** Returns primitive components rendered during the landscape brush pass. */
	virtual TArray<UPrimitiveComponent*> GetBrushRenderableComponents() const { return {}; }
#endif

	/** Queries water surface properties (height, depth, velocity, normal, waves) closest to a world location. */
	virtual TValueOrError<FWaterBodyQueryResult, EWaterBodyQueryError> TryQueryWaterInfoClosestToWorldLocation(const FVector& InWorldLocation, EWaterBodyQueryFlags InQueryFlags, const TOptional<float>& InSplineInputKey = TOptional<float>()) const = 0;

	/** Finds the spline input key closest to the given world location. */
	virtual float FindInputKeyClosestToWorldLocation(const FVector& WorldLocation) const = 0;

	/** Returns a human-readable name identifying this water body for logs and debug HUDs. */
	virtual FString GetWaterBodyDebugName() const { return GetNameSafe(Cast<UObject>(this)); }
};

namespace UE::WaterBody
{
	/** Resolves an IWaterBodyInterface from a primitive component, if one owns or backs it. */
	WATER_API IWaterBodyInterface* ResolveWaterBodyFromPrimitive(UPrimitiveComponent* PrimitiveComponent);

	/** Resolves an IWaterBodyInterface from a physics trace or sweep hit result. */
	WATER_API IWaterBodyInterface* ResolveWaterBodyFromHit(const FHitResult& Hit);
}
