// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InputState.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"

struct FViewCameraState;
struct FHitResult;

namespace PCG::EditorMode::Scene
{
	/** Custom parameters for UI ray casts from the current view into the scene. */
	struct FViewRayParams
	{
		const UWorld* World = nullptr;
		double Distance = UE_DOUBLE_BIG_NUMBER;
		const TArray<const UPrimitiveComponent*>* ComponentsToIgnore = nullptr;
		const TArray<const UPrimitiveComponent*>* AllowedInvisibleComponents = nullptr;
	};

	/** The resulting data from a UI ray cast hit. */
	struct FViewHitResult
	{
		FVector ImpactPosition;
		FVector ImpactNormal;
		double Depth;

		FInputRayHit ToInputRayHit() const
		{
			FInputRayHit OutRayHit;
			OutRayHit.bHit = true;
			OutRayHit.bHasHitNormal = true;
			OutRayHit.HitNormal = ImpactNormal;
			OutRayHit.HitDepth = Depth;
			OutRayHit.HitObject = nullptr;
			OutRayHit.HitOwner = nullptr;

			return OutRayHit;
		}
	};

	/** The hit actor or primitive component is visible. */
	bool IsHitTargetVisible(const FHitResult& HitResult);

	/** Cast a ray and if a hit is recorded, return the hit result nearest object. */
	TOptional<FHitResult> TraceToNearestObject(const FInputDeviceRay& Ray, const FViewRayParams& Params);

	/** Cast a ray from the view and if a hit is recorded, return a condensed view-related hit result. */
	TOptional<FViewHitResult> ViewportRay(const FInputDeviceRay& Ray, const FViewRayParams& Params);

	/** Cast a ray from the view to a plane in space. If a hit is recorded, return a condensed view-related hit result. */
	TOptional<FViewHitResult> ViewportRayAgainstPlane(const FInputDeviceRay& Ray, const FViewRayParams& Params, const FPlane& Plane);

	/** Cast a ray from the view to a plane parallel to the user view. If a hit is recorded, return a condensed view-related hit result. */
	TOptional<FViewHitResult> ViewportRayAgainstCameraPlane(const FInputDeviceRay& Ray, const FViewRayParams& Params, const FViewCameraState& CameraState);
} // namespace PCG::EditorMode::Scene
