// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "RenderGraphFwd.h"
#include "WaterCommon.h"
#include "WaterStageType.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Inputs/WaterInputDispatchData.h"
#include "Inputs/WaterInputBounds.h"
#include "Math/Box.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Math/Vector4.h"
#include "Templates/UniquePtr.h"

class FRDGBuilder;
class FWaterInputBoundsParameters;
class FWaterInputUniformParameters;
struct FWaterInputGenerateData;
struct FWaterInputTileCullData;


/** Optional culling implementation owned by an input proxy. It does not register another input or generate input content. */
class FWaterInputTileCuller
{
public:
	virtual ~FWaterInputTileCuller() {}

	/** Return true after dispatching culling; false requests the default AABB path, without having written any output. */
	virtual bool TryCullTiles_RenderThread(FRDGBuilder& GraphBuilder, const FWaterInputTileCullData& CullData) const = 0;
};

/** Render-thread proxy for one water input. Authored sets or scoped render-thread registrations own it; stage lists borrow it during generation. */
class FWaterInputProxy
{
public:
	virtual ~FWaterInputProxy() {}

	/** Immutable stage declarations, valid for the proxy lifetime. Rebuild the proxy to change membership. */
	virtual TConstArrayView<FWaterStageTypeId> GetSupportedStages() const = 0;

	/** Called by the stage for its selected inputs before generation, so inputs can enqueue shared cached work
	 *  (e.g. FFT spectra) outside the per-input timing scopes that wrap Generate_RenderThread. */
	virtual void PrepareGenerate_RenderThread(FRDGBuilder& InGraphBuilder, const FWaterInputDispatchData& Dispatch) const {}

	/** Enqueue work using the concrete payload defined by Dispatch.GetStageType(). A multi-stage input routes each supported stage here. */
	virtual void Generate_RenderThread(FRDGBuilder& InGraphBuilder, const FWaterInputDispatchData& Dispatch) const = 0;

	/** Cull input-injection tiles for dense RTs or atlases. Uses the optional tile culler, falling back to AABB; overrides may dispatch their own shader. */
	WATER_API virtual void CullTiles_RenderThread(FRDGBuilder& GraphBuilder, const FWaterInputTileCullData& CullData) const;

	/** Set before registration to supply culling independently of this proxy's input generation implementation. */
	void SetTileCuller(TUniquePtr<FWaterInputTileCuller> InTileCuller) { TileCuller = MoveTemp(InTileCuller); }

	/** True when this input blends with previously composited content instead of overwriting it. */
	virtual bool UsesBlend(FWaterStageTypeId StageType) const = 0;

	/** True if this input also contributes to the complete displacement surface used to resolve normals pages. */
	virtual bool AffectsNormalsPages() const { return false; }

	/** Short type name for input diagnostics. */
	virtual const TCHAR* GetInputTypeName() const { return TEXT("Input"); }

	/** Distance fade multiplier applied on top of authored Weight, measured from the nearest point on the enclosing AABB.
	 *  Full weight before the feather region, reaching zero at MaxDistance; 1 when MaxDistance is negative or no observers were recorded. */
	WATER_API float ComputeWeight(TConstArrayView<FVector> InObserverPositions) const;

	/** Zero applies to all writer views; nonzero restricts this input to the matching persistent view key. */
	uint32 GetOwnerViewKey() const { return OwnerViewKey; }

	/** Set before registration to restrict this input to one persistent writer view; zero leaves it shared by all views. */
	void SetOwnerViewKey(uint32 InOwnerViewKey) { OwnerViewKey = InOwnerViewKey; }

	/** Mandatory view routing, independent of optional bounds culling. Call before applying the stage's input limit. */
	bool AppliesToView(uint32 ViewKey) const { return OwnerViewKey == 0 || OwnerViewKey == ViewKey; }

	int32 GetPriority() const { return Priority; }

	/** Set before registration. Replace the proxy to change priority after registration so cached input ordering is rebuilt. */
	void SetPriority(int32 InPriority) { Priority = InPriority; }

	const UE::Geometry::FOrientedBox3d& GetBounds() const { return Bounds; }
	const FBox& GetBoundsAABB() const { return BoundsAABB; }

	/** Requires yaw-only bounds. Use UE::Water::MakeInputBoundsFromActor or MakeInputBoundsFromComponent to enclose pitched or rolled geometry. */
	WATER_API void SetBounds(const UE::Geometry::FOrientedBox3d& InBounds);

	float GetWeight() const { return Weight; }
	void SetWeight(float InWeight) { Weight = InWeight; }
	void ScaleWeight(float InScale) { Weight *= InScale; }

	float GetFeather() const { return Feather; }
	void SetFeather(float InFeather) { Feather = InFeather; }

	float GetMaxDistance() const { return MaxDistance; }
	void SetMaxDistance(float InMaxDistance) { MaxDistance = InMaxDistance; }
	void SetMaxDistanceFeather(float InMaxDistanceFeather) { MaxDistanceFeather = InMaxDistanceFeather; }

	const FString& GetDebugLabel() const { return DebugLabel; }
	void SetDebugLabel(const FString& InDebugLabel) { DebugLabel = InDebugLabel; }

	/** The single water zone this input affects; INDEX_NONE means unresolved. */
	int32 GetZoneIndex() const { return ZoneIndex; }
	void SetZoneIndex(int32 InZoneIndex) { ZoneIndex = InZoneIndex; }

	/** Shared footprint parameters. Use the same translation as the target's texel-to-world mapping. */
	WATER_API TRDGUniformBufferRef<FWaterInputBoundsParameters> CreateWaterInputBoundsUniformBuffer(FRDGBuilder& InGraphBuilder, const FVector& InPreViewTranslation, float InInputWeight) const;

	/** Displacement page routing parameters for the current generation phase. */
	WATER_API TRDGUniformBufferRef<FWaterInputUniformParameters> CreateWaterInputUniformBuffer(FRDGBuilder& InGraphBuilder, const FWaterInputGenerateData& InGenerateData) const;

public:
	/** How the input's write footprint and weight falloff are defined. Set by the owning component; only
	 *  set to modes the input supports (the shared shader weighting handles all of them). */
	EWaterInputBoundsMode BoundsMode = EWaterInputBoundsMode::Radius;

	static constexpr uint32 MaxNumBoundsSplinePoints = 64;

	// xy = world position; zw = ribbon band width (cm) and wave scale (unused in area mode).
	FVector4d BoundsSplinePoints[MaxNumBoundsSplinePoints];

	uint32 NumBoundsSplinePoints = 0;

protected:
	/** Width (world units) of the weight ramp from full strength down to zero at the edge of Bounds. */
	float Feather = 0.0f;

	/** Authored contribution weight; the per-frame ComputeWeight factor applies on top. */
	float Weight = 1.0f;

	/** Skip/fade the input when the nearest point on the enclosing AABB is further than this from every view's observer.
	 *  Negative means no limit. */
	float MaxDistance = -1.0f;

	/** Proportion of MaxDistance over which the distance weight ramps down to zero. */
	float MaxDistanceFeather = 0.1f;

	/** Human-readable owner label for input diagnostics. */
	FString DebugLabel;

private:
	/** Retired with this proxy; no separate registration or lifetime bookkeeping. */
	TUniquePtr<FWaterInputTileCuller> TileCuller;

	UE::Geometry::FOrientedBox3d Bounds{FVector::ZeroVector, FVector(-1.0)};
	FBox BoundsAABB = FBox(ForceInit);
	// Zero applies to all writer views; water writers always have nonzero persistent view keys.
	uint32 OwnerViewKey = 0;
	int32 Priority = 0;
	int32 ZoneIndex = INDEX_NONE;
};
