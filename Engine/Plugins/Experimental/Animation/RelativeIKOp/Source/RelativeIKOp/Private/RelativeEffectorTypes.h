// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "RelativeBodyVolumeShape.h"
#include "Animation/BoneReference.h"
#include "UObject/NameTypes.h"

#include "RelativeEffectorTypes.generated.h"

// Enum for ground plane space notation
UENUM(BlueprintType)
enum class EGroundPlaneSpace : uint8
{
	ComponentSpace,
	WorldSpace,
};


// Represents a node edge entry
USTRUCT(BlueprintType)
struct FRelativeNodeEdgeSettingEntry
{
	GENERATED_BODY()
	
	// Interacting node
	UPROPERTY(EditAnywhere, Category = "Edge")
	FName NodeB = NAME_None;

	// Per-edge weight modifier
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (ClampMin = "0", ClampMax = "1"))
	double Weight = 1.0;
};


// A bone + runtime weight used for both movable effectors and fixed tracking volumes
USTRUCT(BlueprintType)
struct FRelativeNodeSettingEntry
{
	GENERATED_BODY()

	// Bone on the SOURCE skeleton
	UPROPERTY(EditAnywhere, Category = "Bones", meta = (ReinitializeOnEdit, NotOverrideable))
	FBoneReference SourceBone;

	// Per-node weight modifier
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (ClampMin = "0", ClampMax = "1"))
	double Weight = 1.0;
	
	// Intersection weight modifier
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (ClampMin = "0", ClampMax = "1"))
	double PushOutWeight = 1.0;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (TitleProperty=" > {NodeB}"))
	TArray<FRelativeNodeEdgeSettingEntry> NodeEdges = {};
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
	
	// Effector-to-effector amplification is enabled automatically, and bNeverAmplify marks edges that should never be amplified.
	UPROPERTY(EditAnywhere, Category = "Edge", meta = (ReinitializeOnEdit, NotOverrideable))
	bool bNeverAmplify = false;
};

// Runtime volume representation per-node
// TODO: Eventually move this to settings and store from phys asset on property reinit ()
USTRUCT()
struct FRelativeBodyVolumeData
{
	GENERATED_BODY()
	
	UPROPERTY()
	FRelativeBodyVolumeShape SourceVolume;
	
	UPROPERTY()
	FRelativeBodyVolumeShape TargetVolume;
	
	// HACK: Keep track of invalid volumes so that we can drop runtime weight to 0
	bool bValid = false;
};
