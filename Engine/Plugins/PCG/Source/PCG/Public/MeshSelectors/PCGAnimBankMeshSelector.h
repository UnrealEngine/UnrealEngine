// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGPoint.h"
#include "Data/PCGPointData.h"
#include "Engine/CollisionProfile.h"
#include "MeshSelectors/PCGAnimBankMeshDescriptor.h"
#include "MeshSelectors/PCGMeshMaterialOverrideHelper.h"
#include "Metadata/PCGMetadata.h"

#include "MeshSelectors/PCGAnimBankMeshDescriptor.h"

#include "PCGAnimBankMeshSelector.generated.h"

class UPCGPointData;
class UPCGSpatialData;
class UAnimBank;
struct FPCGContext;
struct FPCGAnimBankMeshSpawnerContext;
class UPCGAnimBankMeshSpawnerSettings;

USTRUCT(BlueprintType)
struct FPCGAnimBankMeshInstance
{
	GENERATED_BODY()

	FTransform Transform;
	int32 BankIndex = 0;
};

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
	TArray<FPCGAnimBankMeshInstance> Instances;

	/** Tracks which partition the instance list belongs to. */
	int64 AttributePartitionIndex;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	TWeakObjectPtr<const UPCGPointData> PointData;
	
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	TArray<int32> InstancePointIndices;
};

UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGAnimBankMeshSelector : public UObject 
{
	GENERATED_BODY()

public:
	// ~Begin UObject interface
	virtual void PostLoad() override;
	// ~End UObject interface

	virtual bool SelectInstances(
		FPCGAnimBankMeshSpawnerContext& Context,
		const UPCGAnimBankMeshSpawnerSettings* Settings,
		const UPCGPointData* InPointData,
		TArray<FPCGAnimBankMeshInstanceList>& OutMeshInstances,
		UPCGPointData* OutPointData) const;

public:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector)
	FPCGAttributePropertyInputSelector BankAttribute;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector)
	FPCGAttributePropertyInputSelector SequenceIndexAttribute;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector)
	FPCGAttributePropertyInputSelector MeshAttribute;

	UPROPERTY(EditAnywhere, Category = MeshSelector)
	FPCGSoftAnimBankMeshComponentDescriptor TemplateDescriptor;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector, meta = (InlineEditConditionToggle))
	bool bUseAttributeMaterialOverrides = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, DisplayName = "By Attribute Material Overrides", Category = MeshSelector, meta = (EditCondition = "bUseAttributeMaterialOverrides"))
	TArray<FName> MaterialOverrideAttributes;
};
