// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosCloth/ChaosClothingSimulationCollider.h"
#include "ChaosCloth/ChaosClothingSimulationColliderImpl.h"
#include "ChaosCloth/ChaosClothComplexColliders.h"
#include "ChaosCloth/ChaosClothingSimulationSolver.h"
#include "ChaosCloth/ChaosClothingSimulationCloth.h"
#include "ChaosCloth/ChaosClothingSimulationMesh.h"
#include "ChaosCloth/ChaosClothPrivate.h"
#include "Chaos/Capsule.h"
#include "Chaos/ExtrudedTaperedCapsule.h"
#include "Chaos/Plane.h"
#include "Chaos/Sphere.h"
#include "Chaos/TaperedCylinder.h"
#include "Chaos/TaperedCapsule.h"
#include "Chaos/Convex.h"
#include "Chaos/Levelset.h"
#include "Chaos/ImplicitObjectTransformed.h"
#include "Chaos/WeightedLatticeImplicitObject.h"
#include "ClothingAsset.h"
#include "Engine/SkeletalMesh.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/AggregateGeom.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "HAL/PlatformMath.h"
#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "Chaos/MLLevelset.h"

DECLARE_CYCLE_STAT(TEXT("Chaos Cloth Update Collider"), STAT_ChaosClothingSimulationColliderUpdate, STATGROUP_ChaosCloth);

namespace Chaos
{

namespace ClothingSimulationColliderConsoleVariables
{
	TAutoConsoleVariable<bool> CVarUseOptimizedTaperedCapsule(TEXT("p.ChaosCloth.UseOptimizedTaperedCapsule"), true, TEXT("Use the optimized TaperedCapsule code instead of using a tapered cylinder and two spheres. Note that only optimized TaperedCapsule supports split tapered capsules"));
}

namespace ClothingSimulationColliderPrivate
{
	FORCEINLINE static int32 GetMappedBoneIndex(const TArray<int32>& UsedBoneIndices, int32 BoneIndex)
	{
		return UsedBoneIndices.IsValidIndex(BoneIndex) ? UsedBoneIndices[BoneIndex] : INDEX_NONE;
	}
}

FSimulationColliderBase::FCollisionGeometryCounts FSimulationColliderBase::CountCollisionGeometries(
	const FClothCollisionData& ClothCollisionData,
	const FClothCollisionDataExtended& ClothCollisionDataExtended,
	bool bSupportsComplexColliders)
{
	FCollisionGeometryCounts Counts;

	// Calculate the number of geometries
	Counts.NumSpheres = ClothCollisionData.Spheres.Num();
	Counts.CapsuleEnds.Init(false, Counts.NumSpheres);  // Init on stack for 256 spheres, any number over this will be allocated

	Counts.NumCapsules = ClothCollisionData.SphereConnections.Num();
	for (int32 Index = 0; Index < Counts.NumCapsules; ++Index)
	{
		const FClothCollisionPrim_SphereConnection& Connection = ClothCollisionData.SphereConnections[Index];
		for (int32 SphereIndex : Connection.SphereIndices)
		{
			FBitReference IsCapsuleEnd = Counts.CapsuleEnds[SphereIndex];
			if (!IsCapsuleEnd)
			{
				IsCapsuleEnd = true;
				--Counts.NumSpheres;
			}
		}
	}

	Counts.NumConvexes = ClothCollisionData.Convexes.Num();
	Counts.NumBoxes = ClothCollisionData.Boxes.Num();
	Counts.NumExtrudedCapsules = ClothCollisionData.ExtrudedTaperedCapsules.Num();
	Counts.NumLevelSets = ClothCollisionDataExtended.LevelSets.Num();
	Counts.NumSkinnedLevelSets = ClothCollisionDataExtended.SkinnedLevelSets.Num();
	Counts.NumMLLevelSets = ClothCollisionDataExtended.MLLevelSets.Num();
	Counts.NumSkinnedTriangleMeshes = ClothCollisionDataExtended.SkinnedTriangleMeshes.Num();

	const int32 NumSimpleColliders = Counts.NumSpheres + Counts.NumCapsules + Counts.NumConvexes + Counts.NumBoxes + Counts.NumExtrudedCapsules + Counts.NumLevelSets;
	const int32 NumComplexColliders = Counts.NumSkinnedLevelSets + Counts.NumMLLevelSets + Counts.NumSkinnedTriangleMeshes;

	Counts.NumGeometries = NumSimpleColliders + (bSupportsComplexColliders ? NumComplexColliders : 0);
	return Counts;
}

void FSimulationColliderBase::BuildCollisionGeometries(
	const FCollisionGeometryCounts& Counts,
	const FClothCollisionData& ClothCollisionData,
	const FClothCollisionDataExtended& InClothCollisionDataExtended,
	const FReal InScale,
	const TArray<int32>& UsedBoneIndices,
	const TArray<int32>& UsedSubBoneIndices,
	TArrayView<int32> BoneIndices,
	TArrayView<Softs::FSolverRigidTransform3> BaseTransforms,
	FClothComplexColliders* ComplexColliders,
	TFunctionRef<void(int32 Index, FImplicitObjectPtr&& Geometry)> SetCollisionGeometry)
{
	using namespace ClothingSimulationColliderPrivate;

	const int32 NumSpheres = Counts.NumSpheres;
	const int32 NumCapsules = Counts.NumCapsules;
	const int32 NumConvexes = Counts.NumConvexes;
	const int32 NumBoxes = Counts.NumBoxes;
	const int32 NumExtrudedCapsules = Counts.NumExtrudedCapsules;
	const int32 NumLevelSets = Counts.NumLevelSets;
	const int32 NumSkinnedLevelSets = Counts.NumSkinnedLevelSets;
	const int32 NumMLLevelSets = Counts.NumMLLevelSets;
	const int32 NumSkinnedTriangleMeshes = Counts.NumSkinnedTriangleMeshes;
	const TBitArray<TInlineAllocator<8>>& CapsuleEnds = Counts.CapsuleEnds;

	// Capsules
	const int32 CapsuleIndexOffset = 0;
	if (NumCapsules)
	{
		for (int32 Index = CapsuleIndexOffset; Index < CapsuleIndexOffset + NumCapsules; ++Index)
		{
			const FClothCollisionPrim_SphereConnection& Connection = ClothCollisionData.SphereConnections[Index];

			const int32 SphereIndex0 = Connection.SphereIndices[0];
			const int32 SphereIndex1 = Connection.SphereIndices[1];
			checkSlow(SphereIndex0 != SphereIndex1);
			const FClothCollisionPrim_Sphere& Sphere0 = ClothCollisionData.Spheres[SphereIndex0];
			const FClothCollisionPrim_Sphere& Sphere1 = ClothCollisionData.Spheres[SphereIndex1];

			BoneIndices[Index] = GetMappedBoneIndex(UsedBoneIndices, Sphere0.BoneIndex);
			checkSlow(Sphere0.BoneIndex == Sphere1.BoneIndex);
			UE_CLOGF(Sphere0.BoneIndex != Sphere1.BoneIndex,
				LogChaosCloth, Warning, "Found a legacy cloth asset with a collision capsule spanning across two bones. This is not supported with the current system.");
			UE_LOGF(LogChaosCloth, VeryVerbose, "Found collision capsule on bone index %d.", BoneIndices[Index]);

			const FVec3 X0 = Sphere0.LocalPosition * InScale;
			const FVec3 X1 = Sphere1.LocalPosition * InScale;
			const FVec3 Center = (X0 + X1) * 0.5f;
			const FVec3 Axis = (X1 - X0) * 0.5f;
			const FVec3 P0 = Center - Axis;
			const FVec3 P1 = Center + Axis;

			const FReal Radius0 = Sphere0.Radius * InScale;
			const FReal Radius1 = Sphere1.Radius * InScale;
			FReal MinRadius, MaxRadius;
			if (Radius0 <= Radius1) { MinRadius = Radius0; MaxRadius = Radius1; }
			else { MinRadius = Radius1; MaxRadius = Radius0; }

			BaseTransforms[Index] = Softs::FSolverRigidTransform3::Identity;

			if (Axis.SizeSquared() < SMALL_NUMBER && Connection.OneSidedPlaneNormal.IsNearlyZero())
			{
				// Sphere
				SetCollisionGeometry(Index,
					MakeImplicitObjectPtr<FSphere>(Center, MaxRadius));
			}
			else if (MaxRadius - MinRadius < KINDA_SMALL_NUMBER && Connection.OneSidedPlaneNormal.IsNearlyZero())
			{
				// Capsule
				SetCollisionGeometry(Index,
					MakeImplicitObjectPtr<FCapsule>(P0, P1, MaxRadius));
			}
			else
			{
				if (ClothingSimulationColliderConsoleVariables::CVarUseOptimizedTaperedCapsule.GetValueOnAnyThread())
				{
					SetCollisionGeometry(Index,
						MakeImplicitObjectPtr<FTaperedCapsule>(P0, P1, Radius0, Radius1, Connection.OneSidedPlaneNormal));
				}
				else
				{
					// Tapered capsule approximate by a union of tapered cylinder and two spheres
					TArray<FImplicitObjectPtr> Objects;
					Objects.Reserve(3);
					Objects.Add(MakeImplicitObjectPtr<FTaperedCylinder>(P0, P1, Radius0, Radius1));
					Objects.Add(MakeImplicitObjectPtr<FSphere>(P0, Radius0));
					Objects.Add(MakeImplicitObjectPtr<FSphere>(P1, Radius1));
					SetCollisionGeometry(Index, MakeImplicitObjectPtr<FImplicitObjectUnion>(MoveTemp(Objects)));
				}
			}
		}
	}

	// Spheres
	const int32 SphereIndexOffset = CapsuleIndexOffset + NumCapsules;
	if (NumSpheres != 0)
	{
		for (int32 Index = SphereIndexOffset, SphereIndex = 0; SphereIndex < ClothCollisionData.Spheres.Num(); ++SphereIndex)
		{
			// Skip spheres that are the end caps of capsules.
			if (CapsuleEnds[SphereIndex])
			//if (CapsuleEnds.Contains(SphereIndex))
			{
				continue;
			}

			const FClothCollisionPrim_Sphere& Sphere = ClothCollisionData.Spheres[SphereIndex];

			BoneIndices[Index] = GetMappedBoneIndex(UsedBoneIndices, Sphere.BoneIndex);
			UE_LOGF(LogChaosCloth, VeryVerbose, "Found collision sphere on bone index %d.", BoneIndices[Index]);

			BaseTransforms[Index] = Softs::FSolverRigidTransform3::Identity;

			SetCollisionGeometry(Index,
				MakeImplicitObjectPtr<FSphere>(
					Sphere.LocalPosition * InScale,
					Sphere.Radius * InScale));

			++Index;
		}
	}

	// Convexes
	const int32 ConvexIndexOffset = SphereIndexOffset + NumSpheres;
	if (NumConvexes != 0)
	{
		for (int32 Index = ConvexIndexOffset, ConvexIndex = 0; ConvexIndex < NumConvexes; ++Index, ++ConvexIndex)
		{
			const FClothCollisionPrim_Convex& Convex = ClothCollisionData.Convexes[ConvexIndex];

			BaseTransforms[Index] = Softs::FSolverRigidTransform3(Convex.LocalPosition, Convex.LocalRotation);

			BoneIndices[Index] = GetMappedBoneIndex(UsedBoneIndices, Convex.BoneIndex);
			UE_LOGF(LogChaosCloth, VeryVerbose, "Found collision convex on bone index %d.", BoneIndices[Index]);

			TArray<FConvex::FPlaneType> Planes;
			TArray<TArray<int32>> FaceIndices;

			const int32 NumSurfacePoints = Convex.SurfacePoints.Num();
			const int32 NumFaces = Convex.Faces.Num();

			if (NumSurfacePoints < 4)
			{
				UE_LOGF(LogChaosCloth, Warning, "Invalid convex collision: not enough surface points.");
			}
			else if (NumFaces < 4)
			{
				UE_LOGF(LogChaosCloth, Warning, "Invalid convex collision: not enough faces.");
			}
			else
			{
				// Retrieve convex planes
				Planes.Reserve(NumFaces);
				FaceIndices.Reserve(NumFaces);
				for (const FClothCollisionPrim_ConvexFace& Face : Convex.Faces)
				{
					const FPlane& Plane = Face.Plane;
					FPlane NormalizedPlane(Plane);
					if (!NormalizedPlane.Normalize())
					{
						UE_LOGF(LogChaosCloth, Warning, "Invalid convex collision: bad plane normal.");
						break;
					}
					if (!Face.Indices.Num())
					{
						UE_LOGF(LogChaosCloth, Warning, "Invalid convex collision: no face indices, this asset might be using a deprecated Apex collision shape.");
						break;
					}
					const FConvex::FVec3Type Normal(static_cast<FVector>(NormalizedPlane));
					const FConvex::FVec3Type Base = Normal * NormalizedPlane.W * InScale;
					Planes.Add(FConvex::FPlaneType(Base, Normal));
					FaceIndices.Add(Face.Indices);
				}
			}

			if (Planes.Num() == NumFaces)
			{
				check(Planes.Num() == FaceIndices.Num());

				// Retrieve the convex vertices and face indices
				TArray<FConvex::FVec3Type> Vertices;
				Vertices.SetNum(NumSurfacePoints);
				for (int32 ParticleIndex = 0; ParticleIndex < NumSurfacePoints; ++ParticleIndex)
				{
					Vertices[ParticleIndex] = Convex.SurfacePoints[ParticleIndex];
				}

				// Setup the collision particle geometry
				SetCollisionGeometry(Index, MakeImplicitObjectPtr<FConvex>(MoveTemp(Planes), MoveTemp(FaceIndices), MoveTemp(Vertices)));
			}
			else
			{
				UE_LOGF(LogChaosCloth, Warning, "Replacing invalid convex collision by a default unit sphere.");
				SetCollisionGeometry(Index, MakeImplicitObjectPtr<FSphere>(FVec3(0.0f), 1.0f));  // Default to a unit sphere to replace the faulty convex
			}
		}
	}

	// Boxes
	const int32 BoxIndexOffset = ConvexIndexOffset + NumConvexes;
	if (NumBoxes != 0)
	{		
		for (int32 Index = BoxIndexOffset, BoxIndex = 0; BoxIndex < NumBoxes; ++Index, ++BoxIndex)
		{
			const FClothCollisionPrim_Box& Box = ClothCollisionData.Boxes[BoxIndex];
			
			BaseTransforms[Index] = Softs::FSolverRigidTransform3(Box.LocalPosition, Box.LocalRotation);
			
			BoneIndices[Index] = GetMappedBoneIndex(UsedBoneIndices, Box.BoneIndex);
			UE_LOGF(LogChaosCloth, VeryVerbose, "Found collision box on bone index %d.", BoneIndices[Index]);

			const FVec3 HalfExtents = Box.HalfExtents * InScale;
			SetCollisionGeometry(Index, MakeImplicitObjectPtr<TBox<FReal, 3>>(-HalfExtents, HalfExtents));
		}
	}

	// Extruded Tapered Capsules
	const int32 ExtrudedCapsuleIndexOffset = BoxIndexOffset + NumBoxes;
	if (NumExtrudedCapsules != 0)
	{
		for (int32 Index = ExtrudedCapsuleIndexOffset, ExtrudedCapsuleIndex = 0; ExtrudedCapsuleIndex < NumExtrudedCapsules; ++Index, ++ExtrudedCapsuleIndex)
		{
			const FClothCollisionPrim_ExtrudedTaperedCapsule ExtrudedCapsule = ClothCollisionData.ExtrudedTaperedCapsules[ExtrudedCapsuleIndex];
			BaseTransforms[Index] = Softs::FSolverRigidTransform3::Identity;

			BoneIndices[Index] = GetMappedBoneIndex(UsedBoneIndices, ExtrudedCapsule.BoneIndex);
			UE_LOGF(LogChaosCloth, VeryVerbose, "Found collision ExtrudedCapsule on bone index %d.", BoneIndices[Index]);

			const FVec3f MajorAxis = FVec3f(ExtrudedCapsule.LocalRotation.RotateVector(FVector::UpVector));
			const FVec3f MinorAxis = FVec3f(ExtrudedCapsule.LocalRotation.RotateVector(FVector::ForwardVector));
			SetCollisionGeometry(Index, MakeImplicitObjectPtr<FExtrudedTaperedCapsule>(FVec3f(ExtrudedCapsule.LocalPosition * InScale), MajorAxis, MinorAxis, ExtrudedCapsule.Length * InScale * .5f, ExtrudedCapsule.Width * InScale * .5f, ExtrudedCapsule.Radius1 * InScale, ExtrudedCapsule.Radius2 * InScale));
		}
	}
	
	// Level sets
	const int32 LevelSetIndexOffset = ExtrudedCapsuleIndexOffset + NumExtrudedCapsules;
	if (NumLevelSets != 0)
	{
		for (int32 Index = LevelSetIndexOffset, LevelSetIndex = 0; LevelSetIndex < NumLevelSets; ++Index, ++LevelSetIndex)
		{
			// Always initialize the collision particle transforms before setting any geometry as otherwise NaNs gets detected during the bounding box updates
			BaseTransforms[Index] = Softs::FSolverRigidTransform3::Identity;

			BoneIndices[Index] = GetMappedBoneIndex(UsedBoneIndices, InClothCollisionDataExtended.LevelSets[LevelSetIndex].BoneIndex);
			UE_LOGF(LogChaosCloth, VeryVerbose, "Found collision level set on bone index %d.", BoneIndices[Index]);

			// Setup the collision particle geometry
			FImplicitObjectPtr TransformedLevelSet = MakeImplicitObjectPtr<TImplicitObjectTransformed<FReal, 3>>(InClothCollisionDataExtended.LevelSets[LevelSetIndex].LevelSet->DeepCopyGeometry(),
				TRigidTransform<FReal, 3>(InClothCollisionDataExtended.LevelSets[LevelSetIndex].Transform));
			SetCollisionGeometry(Index, MoveTemp(TransformedLevelSet));
		}
	}

	UE_LOGF(LogChaosCloth, VeryVerbose, "Added collisions: %d spheres, %d capsules, %d convexes, %d boxes, %d extruded tapered capsules, %d level sets.", NumSpheres, NumCapsules, NumConvexes, NumBoxes, NumExtrudedCapsules, NumLevelSets);

	if (ComplexColliders)
	{
		ComplexColliders->Reset();
		ComplexColliders->AddSubBoneIndices(UsedSubBoneIndices);

		const int32 SkinnedLevelSetIndexOffset = LevelSetIndexOffset + NumLevelSets;
		for (int32 Index = SkinnedLevelSetIndexOffset, SkinnedLevelSetIndex = 0; SkinnedLevelSetIndex < NumSkinnedLevelSets; ++Index, ++SkinnedLevelSetIndex)
		{
			// Always initialize the collision particle transforms before setting any geometry as otherwise NaNs gets detected during the bounding box updates
			BaseTransforms[Index] = Softs::FSolverRigidTransform3::Identity;

			BoneIndices[Index] = GetMappedBoneIndex(UsedBoneIndices, InClothCollisionDataExtended.SkinnedLevelSets[SkinnedLevelSetIndex].BoneIndex);
			UE_LOGF(LogChaosCloth, VeryVerbose, "Found collision skinned level set on bone index %d.", BoneIndices[Index]);

			FImplicitObjectPtr SkinnedLevelSet = InClothCollisionDataExtended.SkinnedLevelSets[SkinnedLevelSetIndex].WeightedLevelSet->DeepCopyGeometry();
			ComplexColliders->AddSkinnedLevelSet(Index, InClothCollisionDataExtended.SkinnedLevelSets[SkinnedLevelSetIndex].MappedSkinnedBones, SkinnedLevelSet);
			SetCollisionGeometry(Index, MoveTemp(SkinnedLevelSet));
		}

		const int32 MLLevelSetIndexOffset = SkinnedLevelSetIndexOffset + NumSkinnedLevelSets;
		for (int32 Index = MLLevelSetIndexOffset, MLLevelsetIndex = 0; MLLevelsetIndex < NumMLLevelSets; ++Index, ++MLLevelsetIndex)
		{
			// Always initialize the collision particle transforms before setting any geometry as otherwise NaNs gets detected during the bounding box updates
			BaseTransforms[Index] = Softs::FSolverRigidTransform3::Identity;

			BoneIndices[Index] = GetMappedBoneIndex(UsedBoneIndices, InClothCollisionDataExtended.MLLevelSets[MLLevelsetIndex].BoneIndex);
			UE_LOGF(LogChaosCloth, VeryVerbose, "Found collision ml level set on bone index %d.", BoneIndices[Index]);

			FImplicitObjectPtr MLLevelSet = InClothCollisionDataExtended.MLLevelSets[MLLevelsetIndex].MLLevelSet->CopyGeometry();
			ComplexColliders->AddMLLevelSet(Index, InClothCollisionDataExtended.MLLevelSets[MLLevelsetIndex].MappedActiveBoneIndices, MLLevelSet);
			SetCollisionGeometry(Index, MoveTemp(MLLevelSet));
		}

		const int32 SkinnedTriMeshIndexOffset = MLLevelSetIndexOffset + NumMLLevelSets;
		for (int32 Index = SkinnedTriMeshIndexOffset, SkinnedTriMeshIndex = 0; SkinnedTriMeshIndex < NumSkinnedTriangleMeshes; ++Index, ++SkinnedTriMeshIndex)
		{
			// Always initialize the collision particle transforms before setting any geometry as otherwise NaNs gets detected during the bounding box updates
			BaseTransforms[Index] = Softs::FSolverRigidTransform3::Identity;

			BoneIndices[Index] = GetMappedBoneIndex(UsedBoneIndices, InClothCollisionDataExtended.SkinnedTriangleMeshes[SkinnedTriMeshIndex].BoneIndex);
			UE_LOGF(LogChaosCloth, VeryVerbose, "Found collision skinned triangle mesh on bone index %d.", BoneIndices[Index]);

			FImplicitObjectPtr SkinnedTriMesh = InClothCollisionDataExtended.SkinnedTriangleMeshes[SkinnedTriMeshIndex].SkinnedTriangleMesh->CopyGeometry();
			ComplexColliders->AddSkinnedTriangleMesh(Index, InClothCollisionDataExtended.SkinnedTriangleMeshes[SkinnedTriMeshIndex].MappedSkinnedBones, SkinnedTriMesh);
			SetCollisionGeometry(Index, MoveTemp(SkinnedTriMesh));
		}
	}
}

void FSimulationColliderBase::ExtractPhysicsAssetCollision(
	const UPhysicsAsset* PhysicsAsset,
	const FReferenceSkeleton* ReferenceSkeleton,
	FClothCollisionData& ClothCollisionData,
	FClothCollisionDataExtended& ClothCollisionDataExtended,
	TArray<int32>& UsedBoneIndices,
	TArray<int32>& UsedSubBoneIndices,
	bool bUseSphylsOnly,
	bool bSkipMissingBones)
{
	ClothCollisionData.Reset();
	ClothCollisionDataExtended.Reset();
	UsedBoneIndices.Reset();
	UsedSubBoneIndices.Reset();

	if (PhysicsAsset)
	{
		UsedBoneIndices.Reserve(PhysicsAsset->SkeletalBodySetups.Num());

		for (const USkeletalBodySetup* BodySetup : PhysicsAsset->SkeletalBodySetups)
		{
			if (!BodySetup)
			{
				continue;
			}

			const int32 MeshBoneIndex = ReferenceSkeleton ? ReferenceSkeleton->FindBoneIndex(BodySetup->BoneName) : INDEX_NONE;
			if (bSkipMissingBones && MeshBoneIndex == INDEX_NONE)
			{
				continue;
			}

			const int32 MappedBoneIndex = UsedBoneIndices.Add(MeshBoneIndex);
			ExtractAggregateGeomCollision(BodySetup->AggGeom, MappedBoneIndex, ReferenceSkeleton, ClothCollisionData, ClothCollisionDataExtended, UsedSubBoneIndices, bUseSphylsOnly);
		}  // End for PhysAsset->SkeletalBodySetups
	}  // End if PhysicsAsset
}

void FSimulationColliderBase::ExtractAggregateGeomCollision(
	const FKAggregateGeom& AggGeom,
	int32 MappedBoneIndex,
	const FReferenceSkeleton* ReferenceSkeleton,
	FClothCollisionData& ClothCollisionData,
	FClothCollisionDataExtended& ClothCollisionDataExtended,
	TArray<int32>& UsedSubBoneIndices,
	bool bUseSphylsOnly)
{
	// Add capsules
	if (AggGeom.SphylElems.Num())
	{
		for (const FKSphylElem& SphylElem : AggGeom.SphylElems)
		{
			if (SphylElem.Length == 0.0f)
			{
				// Add extracted sphere collision data
				FClothCollisionPrim_Sphere Sphere;
				Sphere.LocalPosition = SphylElem.Center;
				Sphere.Radius = SphylElem.Radius;
				Sphere.BoneIndex = MappedBoneIndex;
				ClothCollisionData.Spheres.Add(Sphere);
			}
			else
			{
				// Add extracted spheres collision data
				FClothCollisionPrim_Sphere Sphere0;
				FClothCollisionPrim_Sphere Sphere1;
				const FVector OrientedDirection = SphylElem.Rotation.RotateVector(FVector::UpVector);
				const FVector HalfDim = OrientedDirection * (SphylElem.Length / 2.f);
				Sphere0.LocalPosition = SphylElem.Center - HalfDim;
				Sphere1.LocalPosition = SphylElem.Center + HalfDim;
				Sphere0.Radius = SphylElem.Radius;
				Sphere1.Radius = SphylElem.Radius;
				Sphere0.BoneIndex = MappedBoneIndex;
				Sphere1.BoneIndex = MappedBoneIndex;

				// Add extracted sphere connection collision data
				FClothCollisionPrim_SphereConnection SphereConnection;
				SphereConnection.SphereIndices[0] = ClothCollisionData.Spheres.Add(Sphere0);
				SphereConnection.SphereIndices[1] = ClothCollisionData.Spheres.Add(Sphere1);
				ClothCollisionData.SphereConnections.Add(SphereConnection);
			}
		}
	}

	// Add spheres
	for (const FKSphereElem& SphereElem : AggGeom.SphereElems)
	{
		// Add extracted sphere collision data
		FClothCollisionPrim_Sphere Sphere;
		Sphere.LocalPosition = SphereElem.Center;
		Sphere.Radius = SphereElem.Radius;
		Sphere.BoneIndex = MappedBoneIndex;
		ClothCollisionData.Spheres.Add(Sphere);
	}

	// Add tapered capsules
	for (const FKTaperedCapsuleElem& TaperedCapsuleElem : AggGeom.TaperedCapsuleElems)
	{
		if (TaperedCapsuleElem.IsExtruded())
		{
			FClothCollisionPrim_ExtrudedTaperedCapsule Capsule;
			Capsule.LocalPosition = TaperedCapsuleElem.Center;
			Capsule.LocalRotation = TaperedCapsuleElem.Rotation.Quaternion();
			Capsule.Length = TaperedCapsuleElem.Length;
			Capsule.Width = TaperedCapsuleElem.Width;
			Capsule.Radius1 = TaperedCapsuleElem.Radius0;
			Capsule.Radius2 = TaperedCapsuleElem.Radius1;
			Capsule.BoneIndex = MappedBoneIndex;
			ClothCollisionData.ExtrudedTaperedCapsules.Add(MoveTemp(Capsule));
		}
		else if (TaperedCapsuleElem.Length == 0 && !TaperedCapsuleElem.IsOneSidedCollision())
		{
			// Add extracted sphere collision data
			FClothCollisionPrim_Sphere Sphere;
			Sphere.LocalPosition = TaperedCapsuleElem.Center;
			Sphere.Radius = FMath::Max(TaperedCapsuleElem.Radius0, TaperedCapsuleElem.Radius1);
			Sphere.BoneIndex = MappedBoneIndex;
			ClothCollisionData.Spheres.Add(Sphere);
		}
		else
		{
			// Add extracted spheres collision data
			FClothCollisionPrim_Sphere Sphere0;
			FClothCollisionPrim_Sphere Sphere1;
			const FVector OrientedDirection = TaperedCapsuleElem.Rotation.RotateVector(FVector::UpVector);
			const FVector HalfDim = OrientedDirection * (TaperedCapsuleElem.Length / 2.f);
			Sphere0.LocalPosition = TaperedCapsuleElem.Center + HalfDim;
			Sphere1.LocalPosition = TaperedCapsuleElem.Center - HalfDim;
			Sphere0.Radius = TaperedCapsuleElem.Radius0;
			Sphere1.Radius = TaperedCapsuleElem.Radius1;
			Sphere0.BoneIndex = MappedBoneIndex;
			Sphere1.BoneIndex = MappedBoneIndex;

			// Add extracted sphere connection collision data
			FClothCollisionPrim_SphereConnection SphereConnection;
			SphereConnection.SphereIndices[0] = ClothCollisionData.Spheres.Add(Sphere0);
			SphereConnection.SphereIndices[1] = ClothCollisionData.Spheres.Add(Sphere1);
			if (TaperedCapsuleElem.IsOneSidedCollision())
			{
				SphereConnection.OneSidedPlaneNormal = TaperedCapsuleElem.Rotation.RotateVector(FVector::ForwardVector);
			}
			ClothCollisionData.SphereConnections.Add(SphereConnection);
		}
	}

	if (bUseSphylsOnly)
	{
		return;  // Exit now if only spheres and capsules are required
	}

	// Add boxes
	for (const FKBoxElem& BoxElem : AggGeom.BoxElems)
	{
		// Add extracted box collision data
		FClothCollisionPrim_Box Box;
		Box.LocalPosition = BoxElem.Center;
		Box.LocalRotation = BoxElem.Rotation.Quaternion();
		Box.HalfExtents = FVector(BoxElem.X, BoxElem.Y, BoxElem.Z) * 0.5f;
		Box.BoneIndex = MappedBoneIndex;
		ClothCollisionData.Boxes.Add(Box);
	}

	// Add convexes
	for (const FKConvexElem& ConvexElem : AggGeom.ConvexElems)
	{
		// Add stub for extracted collision data
		FClothCollisionPrim_Convex Convex;
		Convex.BoneIndex = MappedBoneIndex;
		const FImplicitObject& ChaosConvexMesh = *ConvexElem.GetChaosConvexMesh();
		const FConvex& ChaosConvex = ChaosConvexMesh.GetObjectChecked<FConvex>();

		// Copy faces' planes and indices
		const TArray<FConvex::FPlaneType>& Faces = ChaosConvex.GetFaces();
		Convex.Faces.SetNum(Faces.Num());
		for (int32 FaceIndex = 0; FaceIndex < Faces.Num(); ++FaceIndex)
		{
			FClothCollisionPrim_ConvexFace& Face = Convex.Faces[FaceIndex];

			// Copy face plane
			const FConvex::FPlaneType& PlaneConcrete = Faces[FaceIndex];
			Face.Plane = FPlane((FVector)PlaneConcrete.X(), (FVector)PlaneConcrete.Normal());

			// Copy face indices
			const int32 NumVertexIndices = ChaosConvex.NumPlaneVertices(FaceIndex);
			Face.Indices.SetNum(NumVertexIndices);
			for (int32 Vertex = 0; Vertex < NumVertexIndices; ++Vertex)
			{
				Face.Indices[Vertex] = ChaosConvex.GetPlaneVertex(FaceIndex, Vertex);
			}
		}

		// Copy surface points
		const int32 NumSurfacePoints = ChaosConvex.NumVertices();
		Convex.SurfacePoints.Reserve(NumSurfacePoints);
		for (int32 ParticleIndex = 0; ParticleIndex < NumSurfacePoints; ++ParticleIndex)
		{
			Convex.SurfacePoints.Add((FVector)ChaosConvex.GetVertex(ParticleIndex));
		}

		// Add extracted collision data
		ClothCollisionData.Convexes.Add(Convex);
	}

	for (const FKLevelSetElem& LevelSetElem : AggGeom.LevelSetElems)
	{
		if (LevelSetElem.GetLevelSet().IsValid())
		{
			ClothCollisionDataExtended.LevelSets.Emplace( LevelSetElem.GetLevelSet(), LevelSetElem.GetTransform(), MappedBoneIndex );
		}
	}

	for (const FKSkinnedLevelSetElem& SkinnedLevelSetElem : AggGeom.SkinnedLevelSetElems)
	{
		if (SkinnedLevelSetElem.WeightedLevelSet().IsValid())
		{
			TArray<int32> MappedSkinnedBones;
			const TArray<FName>& SkinnedBones = SkinnedLevelSetElem.WeightedLevelSet()->GetUsedBones();
			MappedSkinnedBones.Reserve(SkinnedBones.Num());
			for (const FName& SkinnedBoneName : SkinnedBones)
			{
				const int32 SkinnedBoneIndex = ReferenceSkeleton ? ReferenceSkeleton->FindBoneIndex(SkinnedBoneName) : INDEX_NONE;
				const int32 MappedSkinnedBoneIndex = UsedSubBoneIndices.AddUnique(SkinnedBoneIndex);
				MappedSkinnedBones.Add(MappedSkinnedBoneIndex);
			}
			ClothCollisionDataExtended.SkinnedLevelSets.Emplace(SkinnedLevelSetElem.WeightedLevelSet(), MappedBoneIndex, MoveTemp(MappedSkinnedBones));
		}
	}

	for (const FKMLLevelSetElem& MLLevelSetElem : AggGeom.MLLevelSetElems)
	{
		if (MLLevelSetElem.GetMLLevelSet().IsValid())
		{
			TArray<int32> MappedActiveBones;
			const TArray<FName>& ActiveBoneNames = MLLevelSetElem.GetMLLevelSet()->GetActiveBoneNames();
			MappedActiveBones.Reserve(ActiveBoneNames.Num());
			for (const FName& ActiveBoneName : ActiveBoneNames)
			{
				const int32 ActiveBoneIndex = ReferenceSkeleton ? ReferenceSkeleton->FindBoneIndex(ActiveBoneName) : INDEX_NONE;
				const int32 MappedActiveBoneIndex = UsedSubBoneIndices.AddUnique(ActiveBoneIndex);
				MappedActiveBones.Add(MappedActiveBoneIndex);
			}
			ClothCollisionDataExtended.MLLevelSets.Emplace( MLLevelSetElem.GetMLLevelSet(), MappedBoneIndex, MoveTemp(MappedActiveBones));
		}
	}

	for (const FKSkinnedTriangleMeshElem& SkinnedTriangleMeshElem : AggGeom.SkinnedTriangleMeshElems)
	{
		if (SkinnedTriangleMeshElem.GetSkinnedTriangleMesh().IsValid())
		{
			TArray<int32> MappedSkinnedBones;
			const TArray<FName>& SkinnedBones = SkinnedTriangleMeshElem.GetSkinnedTriangleMesh()->GetUsedBones();
			MappedSkinnedBones.Reserve(SkinnedBones.Num());
			for (const FName& SkinnedBoneName : SkinnedBones)
			{
				const int32 SkinnedBoneIndex = ReferenceSkeleton ? ReferenceSkeleton->FindBoneIndex(SkinnedBoneName) : INDEX_NONE;
				const int32 MappedSkinnedBoneIndex = UsedSubBoneIndices.AddUnique(SkinnedBoneIndex);
				MappedSkinnedBones.Add(MappedSkinnedBoneIndex);
			}
			ClothCollisionDataExtended.SkinnedTriangleMeshes.Emplace(SkinnedTriangleMeshElem.GetSkinnedTriangleMesh(), MappedBoneIndex, MoveTemp(MappedSkinnedBones));
		}
	}
}


FReal FSimulationColliderBase::ComputeColliderScale(const FTransform& ComponentToWorldTransform, const FReferenceSkeleton* ReferenceSkeleton, const FString& DebugName)
{
	const FVec3 Scale3D = (FVec3)ComponentToWorldTransform.GetScale3D();
	UE_CLOGF(FMath::Abs(Scale3D.X - Scale3D.Y) > KINDA_SMALL_NUMBER || FMath::Abs(Scale3D.X - Scale3D.Z) > KINDA_SMALL_NUMBER,
		LogChaosCloth, Warning, "Object '%ls' has a non uniform scale, and has a cloth simulation attached. "
			"The collision volumes might no longer correctly match the shape of the mesh. "
			"Please update this component transform scale with the same value for all scale axis.",
		*DebugName);

	// Bake in the authored ref pose scale of the root bone as set by the interchange importer
	const FReal RootBoneScale = ReferenceSkeleton && ReferenceSkeleton->GetRefBonePose().Num() ?
		ReferenceSkeleton->GetRefBonePose()[0].GetScale3D().X : 1.;
	return Scale3D.X * RootBoneScale;
}

TStatId FSimulationColliderBase::GetColliderUpdateStatId()
{
	return GET_STATID(STAT_ChaosClothingSimulationColliderUpdate);
}

template class CHAOSCLOTH_API TSimulationCollider<FClothingSimulationSolver, FClothingSimulationCloth>;

}  // End namespace Chaos
