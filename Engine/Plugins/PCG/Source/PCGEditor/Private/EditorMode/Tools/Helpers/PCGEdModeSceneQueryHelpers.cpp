// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorMode/Tools/Helpers/PCGEdModeSceneQueryHelpers.h"

#include "CollisionQueryParams.h"
#include "BaseGizmos/GizmoMath.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/HitResult.h"
#include "Engine/World.h"

namespace PCG::EditorMode::Scene
{
	bool IsHitTargetVisible(const FHitResult& HitResult)
	{
		if (const AActor* Actor = HitResult.GetActor())
		{
			if (Actor->IsHiddenEd())
			{
				return false;
			}
		}

		if (const UPrimitiveComponent* Component = HitResult.GetComponent())
		{
			if (!Component->IsVisibleInEditor())
			{
				return false;
			}
		}

		return true;
	}

	TOptional<FHitResult> TraceToNearestObject(const FInputDeviceRay& Ray, const FViewRayParams& Params)
	{
		if (!Params.World)
		{
			return {};
		}

		// @todo_pcg: make this configurable
		const FCollisionObjectQueryParams ObjectQueryParams(ECC_WorldStatic);
		FCollisionQueryParams QueryParams = FCollisionQueryParams::DefaultQueryParam;
		QueryParams.bTraceComplex = true;

		TArray<FHitResult> OutHits;
		const FVector& Origin = Ray.WorldRay.Origin;
		const FVector End = Origin + Ray.WorldRay.Direction * Params.Distance;
		if (!Params.World->LineTraceMultiByObjectType(OutHits, Origin, End, ObjectQueryParams, QueryParams))
		{
			return {};
		}

		for (const FHitResult& Hit : OutHits)
		{
			// Skip hits on non-physical components, esp. brush components, like PCG volumes.
			if (Hit.GetComponent() && !Hit.GetComponent()->IsPhysicsCollisionEnabled())
			{
				continue;
			}

			// Check for a visible result
			bool bHitIsValid = IsHitTargetVisible(Hit);
			// If invisible, check if it's explicitly allowed.
			bHitIsValid |= Params.AllowedInvisibleComponents && Params.AllowedInvisibleComponents->Contains(Hit.GetComponent());
			// Check that it's not explicitly ignored.
			bHitIsValid &= !Params.ComponentsToIgnore || !Params.ComponentsToIgnore->Contains(Hit.GetComponent());

			if (bHitIsValid)
			{
				return Hit;
			}
		}

		return {};
	}

	TOptional<FViewHitResult> ViewportRay(const FInputDeviceRay& Ray, const FViewRayParams& Params)
	{
		if (TOptional<FHitResult> Result = TraceToNearestObject(Ray, Params))
		{
			return FViewHitResult(Result->ImpactPoint, Result->ImpactNormal, Result->Distance);
		}
		else
		{
			return {};
		}
	}

	TOptional<FViewHitResult> ViewportRayAgainstPlane(const FInputDeviceRay& Ray, const FViewRayParams& Params, const FPlane& Plane)
	{
		bool bHitPlane = false;
		FVector IntersectionPoint;
		GizmoMath::RayPlaneIntersectionPoint(Plane.GetOrigin(), Plane.GetNormal(), Ray.WorldRay.Origin, Ray.WorldRay.Direction, bHitPlane, IntersectionPoint);

		if (const TOptional<FViewHitResult> HitResult = ViewportRay(Ray, Params))
		{
			// If the plane wasn't hit or the hit result was closer, return it.
			if (!bHitPlane || FVector::DistSquared(Ray.WorldRay.Origin, HitResult->ImpactPosition) < FVector::DistSquared(Ray.WorldRay.Origin, IntersectionPoint))
			{
				return HitResult;
			}
		}

		if (bHitPlane)
		{
			return FViewHitResult(IntersectionPoint, Plane.GetNormal(), FVector::Distance(Ray.WorldRay.Origin, IntersectionPoint));
		}

		return {};
	}

	TOptional<FViewHitResult> ViewportRayAgainstCameraPlane(const FInputDeviceRay& Ray, const FViewRayParams& Params, const FViewCameraState& CameraState)
	{
		const FVector PlaneOrigin = CameraState.Position + CameraState.Forward() * Params.Distance;
		const FVector PlaneNormal = -CameraState.Forward();
		return ViewportRayAgainstPlane(Ray, Params, FPlane(PlaneOrigin, PlaneNormal));
	}
} // namespace PCG::EditorMode::Scene
