// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PVGrowerData.h"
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

struct FPVLightDetection
{
	static TArray<FVector3f> GetApicalRayArray();
	
	static TArray<FPVCollisionData> BuildPVCollisionDataSkeleton(const UPVGrowerData* Skeleton);

	static TArray<FPVRaycastOrigin> BuildPVRayOriginData(const UPVGrowerData* Skeleton);
	
	static TArray<FPVPointLightVectorData> ExecuteLightDetection(const TArray<FPVCollisionData>& CollisionData, const TArray<FPVRaycastOrigin>& RaycastOrigins);

	static void PrintLightDetectionData(TArray<FPVLightDetectionData> LightDetectionData);

	static void PrintPointLightVectorData(TArray<FPVPointLightVectorData> PointLightVectorData);
};
