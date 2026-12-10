// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGData.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/PCGMetadata.h"

#include "PCGMultiDomainData.generated.h"

struct FPCGAttributeAccessorMethods;

namespace PCGMultiDomainDataConstants
{
	const FName Elements1DomainName = "Elements1";
	const FName Elements2DomainName = "Elements2";

	const FPCGMetadataDomainID Elements1DomainID{EPCGMetadataDomainFlag::Custom, 1, Elements1DomainName};
	const FPCGMetadataDomainID Elements2DomainID{EPCGMetadataDomainFlag::Custom, 2, Elements2DomainName};
}

USTRUCT()
struct FPCGDataTypeInfoMultiDomain : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO()
};

/**
 * Test data with two multi-entry domains (Elements1, which is the default, and Elements2) on top of the data domain.
 * Like an attribute set, its metadata is never parented, entries are always copied.
 * Like a spline with its control points, each elements domain keeps the entry key of every element.
 */
UCLASS()
class UPCGMultiDomainData : public UPCGData
{
	GENERATED_BODY()

public:
	UPCGMultiDomainData(const FObjectInitializer& ObjectInitializer);

	/** To register in the FPCGAttributeAccessorFactory, so keys follow the elements rather than the raw metadata entries. See FPCGMultiDomainDataAccessorScope. */
	static FPCGAttributeAccessorMethods GetAccessorMethods();

	// ~Begin UPCGData interface
	PCG_ASSIGN_TYPE_INFO(FPCGDataTypeInfoMultiDomain)
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;

	virtual bool HasCachedLastSelector() const override;
	virtual FPCGAttributePropertyInputSelector GetCachedLastSelector() const override;
	virtual void SetLastSelector(const FPCGAttributePropertySelector& InSelector) override;

	virtual UPCGMultiDomainData* DuplicateData(FPCGContext* Context, bool bInitializeMetadata = true) const override;

	virtual bool SupportsPartitioning(const FPCGMetadataDomainID DomainID) const override;
	virtual TArray<UPCGData*> ApplyPartition(const TArray<TArray<int32>>& InIndices, const FPCGMetadataDomainID DomainID, FPCGContext* InContext) const override;

	virtual FPCGMetadataDomainID GetDefaultMetadataDomainID() const override { return PCGMultiDomainDataConstants::Elements1DomainID; }
	virtual TArray<FPCGMetadataDomainID> GetAllSupportedMetadataDomainIDs() const override { return {PCGMetadataDomainID::Data, PCGMultiDomainDataConstants::Elements1DomainID, PCGMultiDomainDataConstants::Elements2DomainID}; }
	virtual bool SetDomainFromDomainID(const FPCGMetadataDomainID& InDomainID, FPCGAttributePropertySelector& InOutSelector) const override;
	virtual FPCGMetadataDomainID GetMetadataDomainIDFromSelector(const FPCGAttributePropertySelector& InSelector) const override;
	virtual bool MetadataDomainSupportsParenting(const FPCGMetadataDomainID& InDomainID) const override { return false; }
	// ~End UPCGData interface

	// Very crude interface to setup the number of elements. Every new element gets its own metadata entry.
	void SetNumElements1(int32 InNumElements) { SetNumElements(PCGMultiDomainDataConstants::Elements1DomainID, InNumElements); }
	void SetNumElements2(int32 InNumElements) { SetNumElements(PCGMultiDomainDataConstants::Elements2DomainID, InNumElements); }

	int32 GetNumElements1() const { return Elements1EntryKeys.Num(); }
	int32 GetNumElements2() const { return Elements2EntryKeys.Num(); }

	/** Entry key of every element of the given domain. Empty for a domain without elements, like the data domain. */
	TConstArrayView<PCGMetadataEntryKey> GetConstElementsEntryKeys(const FPCGMetadataDomainID& InDomainID) const;

	/** Creates an attribute on the given elements domain, with one value per element. */
	template <typename T> requires (PCG::Private::TIsBasicType<T>::Value == true)
	void CreateAttributeWithValues(const FPCGMetadataDomainID& InDomainID, const FName InAttributeName, TConstArrayView<T> InValues)
	{
		FPCGMetadataDomain* Domain = Metadata->GetMetadataDomain(InDomainID);
		check(Domain);

		FPCGMetadataAttribute<T>* Attribute = Domain->CreateAttribute<T>(InAttributeName, T{}, /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false);
		check(Attribute);

		const TConstArrayView<PCGMetadataEntryKey> EntryKeys = GetConstElementsEntryKeys(InDomainID);
		check(EntryKeys.Num() == InValues.Num());

		for (int32 i = 0; i < InValues.Num(); ++i)
		{
			Attribute->SetValue(EntryKeys[i], InValues[i]);
		}
	}

	/** Value of every element for an attribute of the given elements domain. Empty if there is no attribute of that name and type. */
	template <typename T> requires (PCG::Private::TIsBasicType<T>::Value == true)
	TArray<T> GetAttributeValues(const FPCGMetadataDomainID& InDomainID, const FName InAttributeName) const
	{
		TArray<T> Values;

		const FPCGMetadataDomain* Domain = Metadata->GetConstMetadataDomain(InDomainID);
		if (const FPCGMetadataAttribute<T>* Attribute = Domain ? Domain->GetConstTypedAttribute<T>(InAttributeName) : nullptr)
		{
			for (const PCGMetadataEntryKey EntryKey : GetConstElementsEntryKeys(InDomainID))
			{
				Values.Add(Attribute->GetValueFromItemKey(EntryKey));
			}
		}

		return Values;
	}

private:
	void SetNumElements(const FPCGMetadataDomainID& InDomainID, int32 InNumElements);

	/** Null for a domain without elements. */
	TArray<int64>* GetElementsEntryKeys(const FPCGMetadataDomainID& InDomainID);
	const TArray<int64>* GetElementsEntryKeys(const FPCGMetadataDomainID& InDomainID) const;

	/** Cache to keep track of the latest attribute manipulated on this data. */
	UPROPERTY()
	bool bHasCachedLastSelector = false;

	UPROPERTY()
	FPCGAttributePropertyInputSelector CachedLastSelector;

	UPROPERTY()
	TArray<int64> Elements1EntryKeys; // Needs to be int64 for UHT, but it is a PCGMetadataEntryKey

	UPROPERTY()
	TArray<int64> Elements2EntryKeys; // Needs to be int64 for UHT, but it is a PCGMetadataEntryKey
};

/** Registers the accessor methods of UPCGMultiDomainData for its lifetime. Each test starts its own PCG module, so this has to live inside the test. */
struct FPCGMultiDomainDataAccessorScope
{
	FPCGMultiDomainDataAccessorScope();
	~FPCGMultiDomainDataAccessorScope();

	UE_NONCOPYABLE(FPCGMultiDomainDataAccessorScope)
};
