// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCharacterTargetKeyPoints.generated.h"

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
		return BodyMesh == Other.BodyMesh && HeadMesh == Other.HeadMesh && CombinedMesh == Other.CombinedMesh ;
	}
};

FORCEINLINE uint32 GetTypeHash(const FMetaHumanCharacterTargetMeshKey& Key)
{
	return HashCombine(GetTypeHash(Key.BodyMesh), GetTypeHash(Key.HeadMesh), GetTypeHash(Key.CombinedMesh));
}

USTRUCT()
struct FMetaHumanCharacterTargetKeyPointCollection
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, Category = "Key Points")
	TMap<FMetaHumanCharacterTargetMeshKey, FMetaHumanCharacterTargetKeyPoints> PerMeshTargetKeyPoints;	
};