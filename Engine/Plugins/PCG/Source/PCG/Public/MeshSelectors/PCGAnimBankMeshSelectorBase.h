// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGPoint.h"
#include "Data/PCGPointData.h"
#include "MeshSelectors/PCGAnimBankMeshDescriptor.h"
#include "MeshSelectors/PCGMeshMaterialOverrideHelper.h"
#include "Metadata/PCGMetadata.h"

#include "Engine/CollisionProfile.h"

#include "PCGAnimBankMeshSelectorBase.generated.h"

class UPCGPointData;
class UPCGSpatialData;
class UAnimBank;
struct FPCGContext;
struct FPCGAnimBankMeshSpawnerContext;
class UPCGAnimBankMeshSpawnerSettings;

USTRUCT(BlueprintType)
struct FPCGAnimBankMeshInstanceList
{
	GENERATED_BODY()

	explicit FPCGAnimBankMeshInstanceList(const FPCGSoftAnimBankMeshComponentDescriptor& InDescriptor)
	: Descriptor(InDescriptor)
	, AttributePartitionIndex(INDEX_NONE)
	{}
	
	FPCGAnimBankMeshInstanceList() = default;
	~FPCGAnimBankMeshInstanceList() = default;
	FPCGAnimBankMeshInstanceList(const FPCGAnimBankMeshInstanceList&) = default;
	FPCGAnimBankMeshInstanceList(FPCGAnimBankMeshInstanceList&&) = default;
	FPCGAnimBankMeshInstanceList& operator=(const FPCGAnimBankMeshInstanceList&) = default;
	FPCGAnimBankMeshInstanceList& operator=(FPCGAnimBankMeshInstanceList&&) = default;

	UPROPERTY(EditAnywhere, Category = Settings)
	FPCGSoftAnimBankMeshComponentDescriptor Descriptor;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	TArray<FTransform> Instances;

	/** Tracks which partition the instance list belongs to. */
	int64 AttributePartitionIndex;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	TWeakObjectPtr<const UPCGPointData> PointData;
	
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	TArray<int32> InstancesIndices;
};

UCLASS(Abstract, BlueprintType, ClassGroup = (Procedural))
class PCG_API UPCGAnimBankMeshSelectorBase : public UObject 
{
	GENERATED_BODY()

public:
	virtual bool SelectInstances(
		FPCGAnimBankMeshSpawnerContext& Context,
		const UPCGAnimBankMeshSpawnerSettings* Settings,
		const UPCGPointData* InPointData,
		TArray<FPCGAnimBankMeshInstanceList>& OutMeshInstances,
		UPCGPointData* OutPointData) const PURE_VIRTUAL(UPCGAnimBankMeshSelectorBase::SelectInstances, return true;);
};
