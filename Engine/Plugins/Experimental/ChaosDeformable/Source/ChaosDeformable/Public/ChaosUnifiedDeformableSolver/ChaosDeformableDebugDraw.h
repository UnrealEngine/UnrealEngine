// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Chaos/Deformable/DeformableDebugDraw.h"
#include "HAL/Platform.h"
#include "UObject/NameTypes.h"

// Debug draw modes offered by the deformable editor and dispatched by the unified deformable solver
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
	MuscleActivation,
	MuscleActivationStatistics,
	// Accessory meshes
	AccessoryMesh,
	AccessoryMeshNormals,
	// Reference space
	VelocityScale,
	WindVelocity,
};

// Debug draw settings for the modes above, on top of the Chaos constraint draw settings
struct FUnifiedDeformableDebugDrawParams : FDeformableDebugDrawParams
{
	float PointNormalLength = 20.f;
	float AnimatedNormalLength = 20.f;
	float AerodynamicsLengthScale = 10.f;
	float AccessoryMeshNormalLength = 7.f;
	float WindVelocityLengthScale = .1f;
	float VelocityScaleLength = .1f;
	FName WeightMapName;
	FName MorphTargetName;
	FName AccessoryMeshName;
};
