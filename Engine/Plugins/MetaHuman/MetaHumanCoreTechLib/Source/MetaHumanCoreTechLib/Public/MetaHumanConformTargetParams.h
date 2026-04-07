// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Array.h"        
#include "Containers/Map.h"        
#include "Math/Vector.h"          
#include "MetaHumanConformSolverSettings.h"
#include "Camera/CameraTypes.h"

#include "MetaHumanConformTargetParams.generated.h"

UENUM()
enum class ETargetPartsType
{
	Combined,
	BodyOnly,
	HeadOnly,
	HeadAndBody
};

USTRUCT()
struct FTrackingPoints
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FVector2D> TrackingPoints;
};

USTRUCT()
struct FConformTargetMesh
{
	GENERATED_BODY();
	
	UPROPERTY()
	ETargetPartsType TargetPartsType = ETargetPartsType::Combined;

	UPROPERTY()
	TArray<FVector3f> BodyVertices;

	UPROPERTY()
	TArray<int32> BodyVertexIndices;

	UPROPERTY()
	TArray<FVector3f> BodyJointRotations;

	UPROPERTY()
	TArray<FVector3f> HeadVertices;
	
	UPROPERTY()
	TArray<int32> HeadVertexIndices;
};

/**
* Struct to contain parameters used to conform to a target
*/
USTRUCT()
struct FConformTargetParams
{
	GENERATED_BODY();

	UPROPERTY()
	FConformTargetMesh ConformTargetMesh;

	UPROPERTY()
	TMap<int32, FVector3f> KeyPointTargets;

	UPROPERTY()
	TMap<FString, FTrackingPoints> CurveTrackingPoints;

	UPROPERTY()
	FMinimalViewInfo CameraViewInfo;

	UPROPERTY()
	FIntPoint ImageSize = FIntPoint::ZeroValue;

	UPROPERTY()
	bool bEstimateBodyJointsFromMesh = false;
	
	UPROPERTY()
	TArray<float> StartingHeadModelCoefficients;

	UPROPERTY()
	bool bAutoSolve = false;

	UPROPERTY()
	FBodyConformSolveSettings BodyConformSolveSettings;
};


USTRUCT()
struct FRefinementTargetParams
{
	GENERATED_BODY();

	UPROPERTY()
	FConformTargetMesh ConformTargetMesh;
	
	UPROPERTY()
	TMap<FString, FTrackingPoints> CurveTrackingPoints;
	
	UPROPERTY()
	FMinimalViewInfo CameraViewInfo;
	
	UPROPERTY()
	FIntPoint ImageSize = FIntPoint::ZeroValue;
	
	UPROPERTY()
	FRefinementSettings RefinementSettings;
};