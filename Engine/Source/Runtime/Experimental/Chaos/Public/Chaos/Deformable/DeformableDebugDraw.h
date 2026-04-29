// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Chaos/Declares.h"
#include "Containers/Set.h"
#include "Math/Color.h"
#include "Math/Vector.h"

enum class EDeformableDebugDraw : uint8
{
	None,
	// Mesh
	PhysMeshWired,
	PhysMeshShaded,
	AnimMeshWired,
	// Particles
	ParticleIndices,
	ParticleMass,
	ElementIndices,
	PointNormals,
	PointVelocities,
	AnimNormals,
	OpenEdges,
	Gravity,
	LocalSpace,
	LocalSpaceBoneNames,
	FictitiousAngularForces,
	TeleportReset,
	MaxDistancesAsNumbers,
	// Constraints
	EdgeConstraints,
	BendingConstraints,
	LongRangeConstraints,
	Backstops,
	BackstopDistances,
	MaxDistances,
	AnimDrive,
	SelfCollision,
	SelfIntersection,
	SelfCollisionThickness,
	ExtremeDeformation,
	Wind,
	CollisionSprings,
	StaticSprings,
	Collision,
	SimMorphTarget,
	ClothClothConstraints,
	CollisionWireframe,
	ClothCollisionThickness,
	InnerCollisionThickness,
	KinematicColliderWired,
	KinematicColliderShaded,
	// Shaded mesh
	WeightMap,
	InpaintWeightsMatched,
	SelfCollisionLayers,
};

struct FDeformableDebugDrawFilter
{
	int32 SoftBodyIndex = INDEX_NONE;   // INDEX_NONE = all soft bodies
	int32 ParticleIndex = INDEX_NONE;   // INDEX_NONE = all particles (local index)
	FName VertexSet;                    // None = no vertex set filter
	const TSet<int32>* VertexSetData = nullptr; // Resolved at draw time per-deformable
};

struct FDeformableDebugDrawParams
{
	float PointNormalLength = 20.f;
	float AnimatedNormalLength = 20.f;
	float AerodynamicsLengthScale = 10.f;
	float LocalSpaceScale = 1.f;
	FVector LocalSpaceLocation = FVector::ZeroVector;
	FName WeightMapName;
	FName MorphTargetName;
	FDeformableDebugDrawFilter Filter;
};

namespace DeformableDebugDraw
{
	inline const FLinearColor DynamicColor = FColor::White;
	inline const FLinearColor KinematicColor = FColor::Purple;

	/** Convert a solver-space position to world space using the params' local space transform. */
	template <typename PositionT>
	inline FVector GetWorldPosition(const FDeformableDebugDrawParams& Params, const PositionT& SolverPosition)
	{
		return FVector(SolverPosition) * Params.LocalSpaceScale + Params.LocalSpaceLocation;
	}

	/** Scale a solver-space vector (direction/offset) to world space. */
	template <typename VectorT>
	inline FVector GetWorldVector(const FDeformableDebugDrawParams& Params, const VectorT& SolverVector)
	{
		return FVector(SolverVector) * Params.LocalSpaceScale;
	}
}

namespace DeformableDebugDrawFilter
{
	inline bool ShouldDrawParticle(const FDeformableDebugDrawFilter& Filter, int32 LocalParticleIndex)
	{
		return (Filter.ParticleIndex == INDEX_NONE || Filter.ParticleIndex == LocalParticleIndex)
			&& (!Filter.VertexSetData || Filter.VertexSetData->Contains(LocalParticleIndex));
	}

	inline bool ShouldDrawEdge(const FDeformableDebugDrawFilter& Filter, int32 V0, int32 V1)
	{
		return (Filter.ParticleIndex == INDEX_NONE || Filter.ParticleIndex == V0 || Filter.ParticleIndex == V1)
			&& (!Filter.VertexSetData || Filter.VertexSetData->Contains(V0) || Filter.VertexSetData->Contains(V1));
	}

	inline bool ShouldDrawElement(const FDeformableDebugDrawFilter& Filter, int32 V0, int32 V1, int32 V2)
	{
		return (Filter.ParticleIndex == INDEX_NONE || Filter.ParticleIndex == V0 || Filter.ParticleIndex == V1 || Filter.ParticleIndex == V2)
			&& (!Filter.VertexSetData || Filter.VertexSetData->Contains(V0) || Filter.VertexSetData->Contains(V1) || Filter.VertexSetData->Contains(V2));
	}

	inline bool ShouldDrawElement(const FDeformableDebugDrawFilter& Filter, int32 V0, int32 V1, int32 V2, int32 V3)
	{
		return (Filter.ParticleIndex == INDEX_NONE || Filter.ParticleIndex == V0 || Filter.ParticleIndex == V1 || Filter.ParticleIndex == V2 || Filter.ParticleIndex == V3)
			&& (!Filter.VertexSetData || Filter.VertexSetData->Contains(V0) || Filter.VertexSetData->Contains(V1) || Filter.VertexSetData->Contains(V2) || Filter.VertexSetData->Contains(V3));
	}

	inline bool HasFilter(const FDeformableDebugDrawFilter& Filter)
	{
		return Filter.ParticleIndex != INDEX_NONE || Filter.VertexSetData != nullptr;
	}

	/** Draw binding if any source-local index passes SourceFilter OR any target-local index passes TargetFilter.
	 *  Returns true when neither side has criteria. */
	CHAOS_API bool ShouldDrawCrossAssetBinding(
		const FDeformableDebugDrawFilter& SourceFilter,
		const FDeformableDebugDrawFilter& TargetFilter,
		TConstArrayView<int32> SourceLocalIndices,
		TConstArrayView<int32> TargetLocalIndices);
}

#if CHAOS_DEBUG_DRAW

#include "Chaos/ChaosDebugDrawInterface.h"

/** Mesh adapter for deformable debug draw. Owns geometry + per-vertex color arrays. Uses flat normals (3 unique vertices per triangle via AddTriangle). */
struct FDeformableDebugDrawMesh : public Chaos::IDebugDrawInterface::IDebugDrawMesh
{
	TArray<FVector> Positions;
	TArray<FVector> Normals;
	TArray<FIntVector3> Triangles;
	TArray<FColor> VertexColors;

	CHAOS_API void Reserve(int32 NumTriangles);

	CHAOS_API void AddTriangle(const FVector& P0, const FVector& P1, const FVector& P2,
		const FVector& Normal, FColor C0, FColor C1, FColor C2);

	CHAOS_API virtual int32 GetMaxVertexIndex() const override;
	CHAOS_API virtual bool IsValidVertex(int32 VertexIndex) const override;
	CHAOS_API virtual FVector GetVertexPosition(int32 VertexIndex) const override;
	CHAOS_API virtual FVector GetVertexNormal(int32 VertexIndex) const override;
	CHAOS_API virtual int32 GetMaxTriangleIndex() const override;
	CHAOS_API virtual bool IsValidTriangle(int32 TriangleIndex) const override;
	CHAOS_API virtual FIntVector3 GetTriangle(int32 TriangleIndex) const override;
	CHAOS_API virtual bool HasVertexColor() const override;

protected:
	CHAOS_API virtual FColor GetVertexColorImpl(int32 VertexIndex) const override;
};

/** Free helper functions for common debug draw shapes built from lines. */
namespace DeformableDebugDraw
{
	CHAOS_API void DrawWireTriangle(const Chaos::IDebugDrawInterface& Draw, const FVector& P0, const FVector& P1, const FVector& P2);

	CHAOS_API void DrawWireSphere(const Chaos::IDebugDrawInterface& Draw, const FVector& Center, double Radius, int32 NumSegments = 12);

	CHAOS_API void DrawWireTaperedCylinder(const Chaos::IDebugDrawInterface& Draw, const FVector& Pos0, const FVector& Pos1, double Radius0, double Radius1, int32 NumSides = 6);

	CHAOS_API void DrawWireArc(const Chaos::IDebugDrawInterface& Draw, const FVector& Center, const FVector& Axis0, const FVector& Axis1, double MinAngleDeg, double MaxAngleDeg, double Radius, int32 NumSegments = 10);
}

#endif // CHAOS_DEBUG_DRAW
