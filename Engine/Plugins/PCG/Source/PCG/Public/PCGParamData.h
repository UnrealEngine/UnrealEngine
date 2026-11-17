// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGData.h"
#include "Metadata/PCGMetadata.h"

#include "PCGParamData.generated.h"

namespace PCGParamDataConstants
{
	const FName ElementsDomainName = "Elements";
}

USTRUCT(meta = (PCG_DataTypeDisplayName="Attribute Set"))
struct FPCGDataTypeInfoParam : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_LEGACY_TYPE_INFO(EPCGDataType::Param)

	PCG_API virtual EPCGDataTypeCompatibilityResult IsCompatibleForSubtype(const FPCGDataTypeIdentifier& InType, const FPCGDataTypeIdentifier& OutType, FText* OptionalOutCompatibilityMessage) const override;
	PCG_API virtual bool SupportsConversionTo(const FPCGDataTypeIdentifier& ThisType, const FPCGDataTypeIdentifier& OutputType, TSubclassOf<UPCGSettings>* OptionalOutConversionSettings, FText* OptionalOutCompatibilityMessage) const override;

#if WITH_EDITOR
	PCG_API virtual TOptional<FText> GetSubtypeTooltip(const FPCGDataTypeIdentifier& ThisType) const override;
#endif // WITH_EDITOR

	PCG_API static bool HasValidSubtype(const FPCGDataTypeIdentifier& Id);
};

/**
* Class to hold execution parameters that will be consumed in nodes of the graph
*/
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural), DisplayName = "PCGAttribute Set")
class UPCGParamData : public UPCGData
{
	GENERATED_BODY()

public:
	PCG_API UPCGParamData(const FObjectInitializer& ObjectInitializer);

	// ~Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPCGDataTypeInfoParam)
	PCG_API virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
#if !NO_LOGGING
	PCG_API virtual bool GetDescriptionString(const FPCGDescriptionParams& Params, FString* OutDescription) const override;
#endif // !NO_LOGGING

	PCG_API virtual bool HasCachedLastSelector() const override;
	PCG_API virtual FPCGAttributePropertyInputSelector GetCachedLastSelector() const override;
	PCG_API virtual void SetLastSelector(const FPCGAttributePropertySelector& InSelector) override;

	PCG_API virtual UPCGParamData* DuplicateData(FPCGContext* Context, bool bInitializeMetadata = true) const override;

	PCG_API virtual bool SupportsPartitioning(const FPCGMetadataDomainID DomainID) const override;
	PCG_API virtual TArray<UPCGData*> ApplyPartition(const TArray<TArray<int32>>& InIndices, const FPCGMetadataDomainID DomainID, FPCGContext* InContext) const override;

	virtual FPCGMetadataDomainID GetDefaultMetadataDomainID() const override { return PCGMetadataDomainID::Elements; }
	virtual TArray<FPCGMetadataDomainID> GetAllSupportedMetadataDomainIDs() const override { return {PCGMetadataDomainID::Data, PCGMetadataDomainID::Elements}; }
	PCG_API virtual bool SetDomainFromDomainID(const FPCGMetadataDomainID& InDomainID, FPCGAttributePropertySelector& InOutSelector) const override;
	PCG_API virtual FPCGMetadataDomainID GetMetadataDomainIDFromSelector(const FPCGAttributePropertySelector& InSelector) const override;
	PCG_API virtual bool MetadataDomainSupportsParenting(const FPCGMetadataDomainID& InDomainID) const override;
	// ~End UPCGData interface

	/** Returns the entry for the given name */
	UFUNCTION(BlueprintCallable, Category = Params)
	PCG_API int64 FindMetadataKey(const FName& InName) const;

	/** Creates an entry for the given name, if not already added */
	UFUNCTION(BlueprintCallable, Category = Params)
	PCG_API int64 FindOrAddMetadataKey(const FName& InName);

	/** Creates a new params that keeps only a given key/name */
	UFUNCTION(BlueprintCallable, Category = Params, meta = (DisplayName = "Filter Params By Name"))
	PCG_API UPCGParamData* K2_FilterParamsByName(const FName& InName) const;

	UE_DEPRECATED(5.5, "Call version with FPCGContext parameter")
	UPCGParamData* FilterParamsByName(const FName& InName) const { return FilterParamsByName(nullptr, InName); }

	PCG_API UPCGParamData* FilterParamsByName(FPCGContext* Context, const FName& InName) const;

	UFUNCTION(BlueprintCallable, Category = Params, meta = (DisplayName = "Filter Params By Key"))
	PCG_API UPCGParamData* K2_FilterParamsByKey(int64 InKey) const;

	UE_DEPRECATED(5.5, "Call version with FPCGContext parameter")
	UPCGParamData* FilterParamsByKey(int64 InKey) const { return FilterParamsByKey(nullptr, InKey); }

	PCG_API UPCGParamData* FilterParamsByKey(FPCGContext* Context, int64 InKey) const;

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
