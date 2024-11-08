// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGAnimBankMeshInstanceDataPackerBase.generated.h"

class FPCGMetadataAttributeBase;
class IPCGAttributeAccessor;
class IPCGAttributeAccessorKeys;
class UPCGMetadata;
class UPCGSpatialData;
struct FPCGContext;
struct FPCGAnimBankMeshInstanceList;

USTRUCT(BlueprintType)
struct FPCGAnimBankMeshPackedCustomData
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	int SequenceIndex = 0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	int NumCustomDataFloats = 0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	TArray<float> CustomData;
};

UCLASS(Abstract, BlueprintType, Blueprintable, ClassGroup = (Procedural))
class PCG_API UPCGAnimBankMeshInstanceDataPackerBase : public UObject 
{
	GENERATED_BODY()

public:
	/** Defines the strategy for custom float data packing */
	UFUNCTION(BlueprintNativeEvent, Category = InstancePacking)
	void PackInstances(FPCGContext& Context, const UPCGSpatialData* InSpatialData, const FPCGAnimBankMeshInstanceList& InstanceList, FPCGAnimBankMeshPackedCustomData& OutPackedCustomData) const;

	virtual void PackInstances_Implementation(FPCGContext& Context, const UPCGSpatialData* InSpatialData, const FPCGAnimBankMeshInstanceList& InstanceList, FPCGAnimBankMeshPackedCustomData& OutPackedCustomData) const;

	/** Interprets Metadata TypeId and increments OutPackedCustomData.NumCustomDataFloats appropriately. Returns false if the type could not be interpreted. */
	UFUNCTION(BlueprintCallable, Category = InstancePacking)
	bool AddTypeToPacking(int TypeId, FPCGAnimBankMeshPackedCustomData& OutPackedCustomData) const;

	/** Build a PackedCustomData by processing each attribute in order for each point in the InstanceList */
	UFUNCTION(BlueprintCallable, Category = InstancePacking) 
	void PackCustomDataFromAttributes(const FPCGAnimBankMeshInstanceList& InstanceList, const UPCGMetadata* Metadata, const TArray<FName>& AttributeNames, FPCGAnimBankMeshPackedCustomData& OutPackedCustomData) const;

	/** Build a PackedCustomData by processing each attribute in order for each point in the InstanceList */
	void PackCustomDataFromAttributes(const FPCGAnimBankMeshInstanceList& InstanceList, const TArray<const FPCGMetadataAttributeBase*>& Attributes, FPCGAnimBankMeshPackedCustomData& OutPackedCustomData) const;

	/** Build a PackedCustomData by processing each accessor in order for each point in the InstanceList */
	void PackCustomDataFromAccessors(const FPCGAnimBankMeshInstanceList& InstanceList, TArray<TUniquePtr<const IPCGAttributeAccessor>> Accessors, TArray<TUniquePtr<const IPCGAttributeAccessorKeys>> AccessorKeys, FPCGAnimBankMeshPackedCustomData& OutPackedCustomData) const;

	/** If OutNames is not null, returns a list of all attributes that will be packed. Returns true if this list can be statically determined (prior to execution). */
	virtual bool GetAttributeNames(TArray<FName>* OutNames) { return false; }
};
