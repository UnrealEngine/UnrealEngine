// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGData.h"
#include "Metadata/PCGMetadata.h"

#include "PCGParamData.generated.h"

namespace PCGParamDataConstants
{
	const FName ElementsDomainName = "Elements";
}

/**
* Class to hold execution parameters that will be consumed in nodes of the graph
*/
UCLASS(BlueprintType, ClassGroup = (Procedural), DisplayName = "PCGAttribute Set")
class PCG_API UPCGParamData : public UPCGData
{
	GENERATED_BODY()

public:
	UPCGParamData(const FObjectInitializer& ObjectInitializer);

	// ~Begin UPCGData interface
	virtual EPCGDataType GetDataType() const override { return EPCGDataType::Param; }
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;

	virtual bool HasCachedLastSelector() const override;
	virtual FPCGAttributePropertyInputSelector GetCachedLastSelector() const override;
	virtual void SetLastSelector(const FPCGAttributePropertySelector& InSelector) override;

	virtual UPCGParamData* DuplicateData(FPCGContext* Context, bool bInitializeMetadata = true) const override;

	virtual FPCGMetadataDomainID GetDefaultMetadataDomainID() const override { return PCGMetadataDomainID::Elements; }
	virtual TArray<FPCGMetadataDomainID> GetAllSupportedMetadataDomainIDs() const override { return {PCGMetadataDomainID::Data, PCGMetadataDomainID::Elements}; }
	virtual bool SetDomainFromDomainID(const FPCGMetadataDomainID& InDomainID, FPCGAttributePropertySelector& InOutSelector) const override;
	virtual FPCGMetadataDomainID GetMetadataDomainIDFromSelector(const FPCGAttributePropertySelector& InSelector) const override;
	virtual bool MetadataDomainSupportsParenting(const FPCGMetadataDomainID& InDomainID) const override;
	// ~End UPCGData interface

	/** Returns the entry for the given name */
	UFUNCTION(BlueprintCallable, Category = Params)
	int64 FindMetadataKey(const FName& InName) const;

	/** Creates an entry for the given name, if not already added */
	UFUNCTION(BlueprintCallable, Category = Params)
	int64 FindOrAddMetadataKey(const FName& InName);

	/** Creates a new params that keeps only a given key/name */
	UFUNCTION(BlueprintCallable, Category = Params, meta = (DisplayName = "Filter Params By Name"))
	UPCGParamData* K2_FilterParamsByName(const FName& InName) const;

	UE_DEPRECATED(5.5, "Call version with FPCGContext parameter")
	UPCGParamData* FilterParamsByName(const FName& InName) const { return FilterParamsByName(nullptr, InName); }

	UPCGParamData* FilterParamsByName(FPCGContext* Context, const FName& InName) const;

	UFUNCTION(BlueprintCallable, Category = Params, meta = (DisplayName = "Filter Params By Key"))
	UPCGParamData* K2_FilterParamsByKey(int64 InKey) const;

	UE_DEPRECATED(5.5, "Call version with FPCGContext parameter")
	UPCGParamData* FilterParamsByKey(int64 InKey) const { return FilterParamsByKey(nullptr, InKey); }

	UPCGParamData* FilterParamsByKey(FPCGContext* Context, int64 InKey) const;

protected:
	UPROPERTY()
	TMap<FName, int64> NameMap;

private:
	/** Cache to keep track of the latest attribute manipulated on this data. */
	UPROPERTY()
	bool bHasCachedLastSelector = false;

	UPROPERTY()
	FPCGAttributePropertyInputSelector CachedLastSelector;
};