// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Camera/CameraTypes.h"
#include "MetaHumanCharacterTargetKeyPoints.generated.h"

UENUM()
enum class EKeyPointType : uint8
{
	Custom,    
	PresetMH, 
	PresetTarget  
};

USTRUCT()
struct FMetaHumanCharacterTargetKeyPoints
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Key Points")
	TMap<FName, int32> CharacterBodyVertexIndexes;
	
	UPROPERTY(EditAnywhere, Category = "Key Points")
	TMap<FName, int32> CharacterHeadVertexIndexes;
	
	UPROPERTY(EditAnywhere, Category = "Key Points")
	TMap<FName, FVector3f> TargetBodyPositions;
	
	UPROPERTY(EditAnywhere, Category = "Key Points")
	TMap<FName, FVector3f> TargetHeadPositions;


	bool operator==(const FMetaHumanCharacterTargetKeyPoints& Other) const
	{
		return CharacterBodyVertexIndexes.OrderIndependentCompareEqual(Other.CharacterBodyVertexIndexes) && 
			CharacterHeadVertexIndexes.OrderIndependentCompareEqual(Other.CharacterHeadVertexIndexes) && 
			TargetBodyPositions.OrderIndependentCompareEqual(Other.TargetBodyPositions) &&
			TargetHeadPositions.OrderIndependentCompareEqual(Other.TargetHeadPositions);
	}
	
	bool operator!=(const FMetaHumanCharacterTargetKeyPoints& Other) const
	{
		return !(*this == Other);
	}
};

USTRUCT()
struct FMetaHumanCharacterTargetMeshKey
{
	GENERATED_BODY()

	UPROPERTY()
	TSoftObjectPtr<UObject> BodyMesh;

	UPROPERTY()
	TSoftObjectPtr<UObject> HeadMesh;
	
	UPROPERTY()
	TSoftObjectPtr<UObject> CombinedMesh;

	bool operator==(const FMetaHumanCharacterTargetMeshKey& Other) const
	{
		return BodyMesh == Other.BodyMesh && HeadMesh == Other.HeadMesh && CombinedMesh == Other.CombinedMesh;
	}
};

FORCEINLINE FArchive& operator<<(FArchive& Ar, FMetaHumanCharacterTargetMeshKey& K)
{
	Ar << K.BodyMesh;
	Ar << K.HeadMesh;
	Ar << K.CombinedMesh;
	return Ar;
}

FORCEINLINE uint32 GetTypeHash(const FMetaHumanCharacterTargetMeshKey& Key)
{
	return HashCombine(GetTypeHash(Key.BodyMesh), GetTypeHash(Key.HeadMesh), GetTypeHash(Key.CombinedMesh));
}

FORCEINLINE bool operator<(const FMetaHumanCharacterTargetMeshKey& Left,
						   const FMetaHumanCharacterTargetMeshKey& Right)
{
	auto ComparePaths = [](const TSoftObjectPtr<UObject>& Left,
				  const TSoftObjectPtr<UObject>& Right)
		{
			return Left.ToSoftObjectPath().ToString() < Right.ToSoftObjectPath().ToString();
		};

	if (ComparePaths(Left.BodyMesh, Right.BodyMesh)) return true;
	if (ComparePaths(Right.BodyMesh, Left.BodyMesh)) return false;

	if (ComparePaths(Left.HeadMesh, Right.HeadMesh)) return true;
	if (ComparePaths(Right.HeadMesh, Left.HeadMesh)) return false;

	return ComparePaths(Left.CombinedMesh, Right.CombinedMesh);
}

USTRUCT()
struct FMetaHumanCharacterTargetKeyPointCollection
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, Category = "Key Points")
	TMap<FMetaHumanCharacterTargetMeshKey, FMetaHumanCharacterTargetKeyPoints> PerMeshTargetKeyPoints;	
};

USTRUCT()
struct FMetaHumanCharacterCurveTrackingPoints
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FVector2D> Points;
};

USTRUCT()
struct FMetaHumanCharacterTargetTrackingResults
{
	GENERATED_BODY()

	UPROPERTY()
	FMinimalViewInfo CameraViewInfo;

	UPROPERTY()
	FIntPoint ImageSize = FIntPoint::ZeroValue;

	UPROPERTY()
	TMap<FString, FMetaHumanCharacterCurveTrackingPoints> CurveTrackingPoints;

	UPROPERTY()
	TArray<FColor> TrackedImage;
};

USTRUCT()
struct FMetaHumanCharacterTargetTrackingResultsCollection
{
	GENERATED_BODY()

	UPROPERTY()
	TMap<FMetaHumanCharacterTargetMeshKey, FMetaHumanCharacterTargetTrackingResults> PerMeshTrackingResults;
};