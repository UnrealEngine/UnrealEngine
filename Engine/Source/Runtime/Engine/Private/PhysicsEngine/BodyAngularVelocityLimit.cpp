// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Physics/BodyAngularVelocityLimit.h"

#include "Containers/Array.h"
#include "Engine/EngineTypes.h"
#include "Math/Box.h"
#include "Math/NumericLimits.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "PhysicsEngine/AggregateGeom.h"

namespace
{
	// Thickness is the shape's thinnest size in its own axes, not its bounds in body space, so a rotated thin shape
	// keeps its thickness. The body-space bounds only grow the angular radius, which is the conservative direction.
	// Chaos builds every primitive with at least UE_KINDA_SMALL_NUMBER half-extents, so a zero-sized dimension
	// still counts as a thickness instead of leaving the whole body unlimited
	void AccumulateShape(float Thickness, const FBox& BodyBounds, float& InOutThinnest, FBox& InOutUnion, int32& InOutNumShapes)
	{
		if (BodyBounds.IsValid)
		{
			InOutThinnest = FMath::Min(InOutThinnest, FMath::Max(Thickness, 2.0f * UE_KINDA_SMALL_NUMBER));
			InOutUnion += BodyBounds;
			++InOutNumShapes;
		}
	}

	// Chaos scales a shape in body space after the shape's own rotation. Without rotation the shape's local size
	// scales per axis; with rotation the smallest local size under the smallest scale is a size the scaled shape
	// does not fall below in any direction
	float ScaledLocalThickness(const FBox& LocalBounds, const FTransform& ShapeTransform, const FVector& Scale3D)
	{
		const FVector Size = LocalBounds.GetSize();
		const FVector ScaleAbs = Scale3D.GetAbs();
		if (ShapeTransform.GetRotation().IsIdentity(UE_KINDA_SMALL_NUMBER))
		{
			return static_cast<float>((Size * ScaleAbs).GetMin());
		}
		return static_cast<float>(Size.GetMin() * ScaleAbs.GetMin());
	}

	// Chaos bakes a convex element's transform into its vertices and scales them in body space, which shears a
	// rotated shape under non-uniform scale in a way an FTransform cannot hold, so those bounds come from the corners
	// directly. The union with the composed-transform bounds also covers a shape scaled before its rotation
	FBox BodyBoundsOfLocalBox(const FBox& LocalBounds, const FTransform& ShapeTransform, const FVector& Scale3D)
	{
		FBox Bounds = LocalBounds.TransformBy(ShapeTransform * FTransform(FQuat::Identity, FVector::ZeroVector, Scale3D));
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVector LocalCorner((Corner & 1) ? LocalBounds.Max.X : LocalBounds.Min.X, (Corner & 2) ? LocalBounds.Max.Y : LocalBounds.Min.Y, (Corner & 4) ? LocalBounds.Max.Z : LocalBounds.Min.Z);
			Bounds += ShapeTransform.TransformPosition(LocalCorner) * Scale3D;
		}
		return Bounds;
	}

	// The farthest point of the body travels AngularRadius * W * Dt in one step; keep that under the allowed fraction
	// of the thinnest extent
	float EstimateFromExtents(float ThinnestExtent, float AngularRadius, float Dt, float ExtentFraction)
	{
		if (ThinnestExtent <= UE_KINDA_SMALL_NUMBER || AngularRadius <= UE_KINDA_SMALL_NUMBER || Dt <= UE_SMALL_NUMBER || ExtentFraction <= 0.0f)
		{
			return 0.0f;
		}

		return ExtentFraction * ThinnestExtent / (AngularRadius * Dt);
	}
}

float UE::Physics::EstimateSafeMaxAngularVelocityInRadians(const FKAggregateGeom& AggGeom, const FVector& Scale3D, float Dt, float ExtentFraction)
{
	float Thinnest = TNumericLimits<float>::Max();
	FBox Union(ForceInit);
	int32 NumShapes = 0;
	int32 NumSpheres = 0;

	// Primitives are measured on the shapes Chaos builds from GetFinalScaled, which scales each axis
	for (const FKSphereElem& Elem : AggGeom.SphereElems)
	{
		if (CollisionEnabledHasPhysics(Elem.GetCollisionEnabled()))
		{
			const FKSphereElem Scaled = Elem.GetFinalScaled(Scale3D, FTransform::Identity);
			AccumulateShape(2.0f * Scaled.Radius, Scaled.CalcAABB(FTransform::Identity, 1.0f), Thinnest, Union, NumShapes);
			++NumSpheres;
		}
	}
	for (const FKBoxElem& Elem : AggGeom.BoxElems)
	{
		if (CollisionEnabledHasPhysics(Elem.GetCollisionEnabled()))
		{
			const FKBoxElem Scaled = Elem.GetFinalScaled(Scale3D, FTransform::Identity);
			AccumulateShape(FMath::Min3(Scaled.X, Scaled.Y, Scaled.Z), Scaled.CalcAABB(FTransform::Identity, 1.0f), Thinnest, Union, NumShapes);
		}
	}
	for (const FKSphylElem& Elem : AggGeom.SphylElems)
	{
		if (CollisionEnabledHasPhysics(Elem.GetCollisionEnabled()))
		{
			const FKSphylElem Scaled = Elem.GetFinalScaled(Scale3D, FTransform::Identity);
			AccumulateShape(2.0f * Scaled.Radius, Scaled.CalcAABB(FTransform::Identity, 1.0f), Thinnest, Union, NumShapes);
		}
	}
	for (const FKTaperedCapsuleElem& Elem : AggGeom.TaperedCapsuleElems)
	{
		if (CollisionEnabledHasPhysics(Elem.GetCollisionEnabled()))
		{
			const FKTaperedCapsuleElem Scaled = Elem.GetFinalScaled(Scale3D, FTransform::Identity);
			AccumulateShape(2.0f * FMath::Min(Scaled.Radius0, Scaled.Radius1), Scaled.CalcAABB(FTransform::Identity, 1.0f), Thinnest, Union, NumShapes);
		}
	}

	// Convex and level set shapes are measured by their own local bounds
	for (const FKConvexElem& Elem : AggGeom.ConvexElems)
	{
		if (CollisionEnabledHasPhysics(Elem.GetCollisionEnabled()))
		{
			AccumulateShape(ScaledLocalThickness(Elem.ElemBox, Elem.GetTransform(), Scale3D), BodyBoundsOfLocalBox(Elem.ElemBox, Elem.GetTransform(), Scale3D), Thinnest, Union, NumShapes);
		}
	}
	for (const FKLevelSetElem& Elem : AggGeom.LevelSetElems)
	{
		if (CollisionEnabledHasPhysics(Elem.GetCollisionEnabled()))
		{
			AccumulateShape(ScaledLocalThickness(Elem.UntransformedAABB(), Elem.GetTransform(), Scale3D), BodyBoundsOfLocalBox(Elem.UntransformedAABB(), Elem.GetTransform(), Scale3D), Thinnest, Union, NumShapes);
		}
	}
	for (const FKMLLevelSetElem& Elem : AggGeom.MLLevelSetElems)
	{
		if (CollisionEnabledHasPhysics(Elem.GetCollisionEnabled()))
		{
			AccumulateShape(ScaledLocalThickness(Elem.UntransformedAABB(), Elem.GetTransform(), Scale3D), BodyBoundsOfLocalBox(Elem.UntransformedAABB(), Elem.GetTransform(), Scale3D), Thinnest, Union, NumShapes);
		}
	}

	// Skinned shapes expose no local bounds; their bounds in body space stand in
	for (const FKSkinnedLevelSetElem& Elem : AggGeom.SkinnedLevelSetElems)
	{
		if (CollisionEnabledHasPhysics(Elem.GetCollisionEnabled()))
		{
			const FBox Bounds = Elem.CalcAABB(FTransform::Identity, Scale3D);
			AccumulateShape(static_cast<float>(Bounds.GetSize().GetMin()), Bounds, Thinnest, Union, NumShapes);
		}
	}
	for (const FKSkinnedTriangleMeshElem& Elem : AggGeom.SkinnedTriangleMeshElems)
	{
		if (CollisionEnabledHasPhysics(Elem.GetCollisionEnabled()))
		{
			const FBox Bounds = Elem.CalcAABB(FTransform::Identity, Scale3D);
			AccumulateShape(static_cast<float>(Bounds.GetSize().GetMin()), Bounds, Thinnest, Union, NumShapes);
		}
	}

	// A body that is one sphere rotates about that sphere's center, so its surface cannot move into anything
	if (!Union.IsValid || (NumShapes == 1 && NumSpheres == 1))
	{
		return 0.0f;
	}

	// Chaos clamps the size of W without knowing the rotation axis, so the thinnest size bounds the worst case
	return EstimateFromExtents(Thinnest, static_cast<float>(Union.GetExtent().Size()), Dt, ExtentFraction);
}
