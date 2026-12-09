// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGPoint.h"
#include "Data/PCGBasePointData.h"
#include "Engine/CollisionProfile.h"
#include "MeshSelectors/PCGSkinnedMeshDescriptor.h"
#include "MeshSelectors/PCGMeshMaterialOverrideHelper.h"
#include "Metadata/PCGMetadata.h"
#include "PCGSkinnedMeshSelector.generated.h"

class UPCGBasePointData;
class UPCGPointData;
class UPCGSpatialData;
struct FPCGContext;
struct FPCGMeshInstanceList;
struct FPCGMeshSpawnerContextBase;
class UPCGSkinnedMeshSpawnerSettings;

using FPCGSkinnedMeshSpawnerContext = FPCGMeshSpawnerContextBase;

PRAGMA_DISABLE_DEPRECATION_WARNINGS

USTRUCT(BlueprintType)
struct UE_DEPRECATED(6.0, "Superseded by FPCGMeshInstanceList's transform and animation index arrays.") FPCGSkinnedMeshInstance
{
	GENERATED_BODY()

	FTransform Transform;

	/** Sequence index into the instance list's transform provider. */
	int32 AnimationIndex = INDEX_NONE;
};

USTRUCT(BlueprintType)
struct UE_DEPRECATED(6.0, "Use FPCGMeshInstanceList instead.") FPCGSkinnedMeshInstanceList
{
	GENERATED_BODY()

	explicit FPCGSkinnedMeshInstanceList(const FPCGSoftSkinnedMeshComponentDescriptor& InDescriptor)
	: Descriptor(InDescriptor)
	, AttributePartitionIndex(INDEX_NONE)
	{}
	
	FPCGSkinnedMeshInstanceList() = default;
	~FPCGSkinnedMeshInstanceList() = default;
	FPCGSkinnedMeshInstanceList(const FPCGSkinnedMeshInstanceList&) = default;
	FPCGSkinnedMeshInstanceList(FPCGSkinnedMeshInstanceList&&) = default;
	FPCGSkinnedMeshInstanceList& operator=(const FPCGSkinnedMeshInstanceList&) = default;
	FPCGSkinnedMeshInstanceList& operator=(FPCGSkinnedMeshInstanceList&&) = default;

	UPROPERTY(EditAnywhere, Category = Settings)
	FPCGSoftSkinnedMeshComponentDescriptor Descriptor;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	TArray<FPCGSkinnedMeshInstance> Instances;

	/** Tracks which partition the instance list belongs to. */
	int64 AttributePartitionIndex;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	TWeakObjectPtr<const UPCGBasePointData> PointData;
	
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	TArray<int32> InstancePointIndices;
};

UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UE_DEPRECATED(6.0, "Use FPCGMeshSelectorByAttributeStruct instead.") UPCGSkinnedMeshSelector : public UObject
{
	GENERATED_BODY()

public:
	// ~Begin UObject interface
	PCG_API virtual void PostLoad() override;
	// ~End UObject interface

	PCG_API virtual bool SelectMeshInstances(
		FPCGSkinnedMeshSpawnerContext& Context,
		const UPCGSkinnedMeshSpawnerSettings* Settings,
		const UPCGBasePointData* InPointData,
		TArray<FPCGMeshInstanceList>& OutMeshInstances,
		UPCGBasePointData* OutPointData) const;

public:
	/** Attribute in the input data that contains the path to the skinned mesh to spawn. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector)
	FPCGAttributePropertyInputSelector MeshAttribute;

	UPROPERTY(EditAnywhere, Category = MeshSelector)
	FPCGSoftSkinnedMeshComponentDescriptor TemplateDescriptor;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector, meta = (InlineEditConditionToggle))
	bool bUseAttributeMaterialOverrides = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, DisplayName = "By Attribute Material Overrides", Category = MeshSelector, meta = (EditCondition = "bUseAttributeMaterialOverrides"))
	TArray<FName> MaterialOverrideAttributes;

	// Deprecated section
public:
	UE_DEPRECATED(6.0, "Call / Override SelectMeshInstances with UPCGBasePointData parameter")
	PCG_API virtual bool SelectInstances(
		FPCGSkinnedMeshSpawnerContext& Context,
		const UPCGSkinnedMeshSpawnerSettings* Settings,
		const UPCGPointData* InPointData,
		TArray<FPCGSkinnedMeshInstanceList>& OutMeshInstances,
		UPCGPointData* OutPointData) const;
};

PRAGMA_ENABLE_DEPRECATION_WARNINGS
