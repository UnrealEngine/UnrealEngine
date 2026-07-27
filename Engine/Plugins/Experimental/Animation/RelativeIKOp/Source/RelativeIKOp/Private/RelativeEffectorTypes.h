// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Animation/BoneReference.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "RelativeBodyVolumeShape.h"

#include "RelativeEffectorTypes.generated.h"

// A bone + source/target volume pair, used for both movable effectors and fixed tracking volumes
USTRUCT(BlueprintType)
struct FRelativeBodyVolumeEntry
{
	GENERATED_BODY()

	// Display name for this entry
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Name", meta = (ReinitializeOnEdit, NotOverrideable))
	FName Label;

	// Bone on the SOURCE skeleton
	UPROPERTY(EditAnywhere, Category = "Bones", meta = (ReinitializeOnEdit, NotOverrideable))
	FBoneReference SourceBone;
	
	// Volume shape on the SOURCE skeleton
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Volumes", meta = (NotOverrideable))
	FRelativeBodyVolumeShape SourceVolume;

	// Volume shape on the TARGET skeleton
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Volumes", meta = (NotOverrideable))
	FRelativeBodyVolumeShape TargetVolume;

	// Per-node weight modifier
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (ClampMin = "0", ClampMax = "1"))
	double Weight = 1.0;
};

// Represents a single effector-effector edge entry
// TODO: This isn't technically necessary but specifying allows us to not generate most effector-effector edges
USTRUCT(BlueprintType)
struct FEffectorEffectorEdge
{
	GENERATED_BODY()
	
	// First effector node
	UPROPERTY(EditAnywhere, Category = "Edge", meta = (ReinitializeOnEdit, NotOverrideable))
	FName EffectorA;
	
	// Second effector node
	UPROPERTY(EditAnywhere, Category = "Edge", meta = (ReinitializeOnEdit, NotOverrideable))
	FName EffectorB;
	
	// Per-edge weight modifier
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Edge", meta = (ClampMin = "0", ClampMax = "1"))
	double Weight = 1.0;
};
