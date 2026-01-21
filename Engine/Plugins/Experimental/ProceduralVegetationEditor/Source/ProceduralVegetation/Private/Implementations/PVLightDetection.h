// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RHIFwd.h"
#include "Facades/PVPointFacade.h"
#include "Facades/PVBranchFacade.h"
#include "Facades/PVFoliageFacade.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "PVGrowerData.h"
#include "Nodes/PVObjectInteractionSettings.h"
#include "PVLightDetection.generated.h"

UENUM(BlueprintType)
enum class EPVLightDetectionCollisionType : uint8
{
	Cylinder,
	TaperedCylinder,
	Card,
	Mesh
};

struct FPVRaycastOrigin
{
	int32 PointNumber;
	int32 BranchNumber;
	FVector3f Position;
};

struct FPVCollisionData
{
	int32 PointNumber;
	int32 BranchNumber;
	int32 ApicalRay;
	int32 Type;
	FVector3f Position;
	FVector3f Direction;
	FVector3f Extents;
};

struct FPVLightDetectionData
{
	int32 PointNumber;
	int32 RayNumber;
	FVector3f Direction;
	float LightValue;
	int32 Hits;
	int32 FaliureType;
};

struct FPVPointLightVectorData
{
	int32 PointNumber;
	float LightAvailable;
	FVector3f LightOptimalDirection;
	FVector3f LightSubOptimalDirection;
};

struct FPVMeshTransformData
{
	FMatrix44f Transform;
	int32 StartVertex;
	int32 EndVertex;
	int32 StartIndex;
	int32 EndIndex;
};

struct FPVColliderMeshData
{
	TArray<FVector3f> Vertices;
	TArray<uint32> Indices;

	TArray<FPVMeshTransformData> Transforms;
};

struct FPVLightDetection
{
	static TArray<FVector3f> GetApicalRayArray();
	
	static TArray<FPVCollisionData> BuildPVCollisionDataSkeleton(const UPVGrowerData* Skeleton);

	static TArray<FPVRaycastOrigin> BuildPVRayOriginData(const UPVGrowerData* Skeleton);

	static void BuildPVCollisionData(const TArray<FPVColliderParams>& Colliders, FPVColliderMeshData& MeshColliderData);
	
	static TArray<FPVPointLightVectorData> ExecuteLightDetection(TArray<FPVCollisionData> CollisionData, TArray<FPVRaycastOrigin> RaycastOrigins, const FPVColliderMeshData& MeshColliderData);

	static void PrintLightDetectionData(TArray<FPVLightDetectionData> LightDetectionData);

	static void PrintPointLightVectorData(TArray<FPVPointLightVectorData> PointLightVectorData);
};
