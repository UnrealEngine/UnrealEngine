// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Data/PCGMultiDomainData.h"

#include "PCGContext.h"
#include "Metadata/PCGMetadataAttribute.h"
#include "Metadata/PCGMetadataDomain.h"
#include "Metadata/Accessors/PCGAttributeAccessorFactory.h"
#include "Metadata/Accessors/PCGAttributeAccessorKeys.h"
#include "Utils/PCGValueRange.h"

#include "Serialization/ArchiveCrc32.h"

PCG_DEFINE_TYPE_INFO(FPCGDataTypeInfoMultiDomain, UPCGMultiDomainData)

UPCGMultiDomainData::UPCGMultiDomainData(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	Metadata = ObjectInitializer.CreateDefaultSubobject<UPCGMetadata>(this, TEXT("Metadata"));
	for (const FPCGMetadataDomainID& DomainID : UPCGMultiDomainData::GetAllSupportedMetadataDomainIDs())
	{
		Metadata->SetupDomain(DomainID, DomainID == UPCGMultiDomainData::GetDefaultMetadataDomainID());
	}
}

FPCGAttributeAccessorMethods UPCGMultiDomainData::GetAccessorMethods()
{
	// Returning null for the domains without elements falls back on the default keys.
	auto CreateAccessorKeysFunc = [](UPCGData* InData, const FPCGAttributePropertySelector& InSelector, bool bQuiet) -> TUniquePtr<IPCGAttributeAccessorKeys>
	{
		UPCGMultiDomainData* MultiDomainData = CastChecked<UPCGMultiDomainData>(InData);
		TArray<int64>* EntryKeys = MultiDomainData->GetElementsEntryKeys(MultiDomainData->GetMetadataDomainIDFromSelector(InSelector));
		return EntryKeys ? MakeUnique<FPCGAttributeAccessorKeysEntries>(TArrayView<PCGMetadataEntryKey>(*EntryKeys)) : nullptr;
	};

	auto CreateConstAccessorKeysFunc = [](const UPCGData* InData, const FPCGAttributePropertySelector& InSelector, bool bQuiet) -> TUniquePtr<const IPCGAttributeAccessorKeys>
	{
		const UPCGMultiDomainData* MultiDomainData = CastChecked<UPCGMultiDomainData>(InData);
		const TArray<int64>* EntryKeys = MultiDomainData->GetElementsEntryKeys(MultiDomainData->GetMetadataDomainIDFromSelector(InSelector));
		return EntryKeys ? MakeUnique<const FPCGAttributeAccessorKeysEntries>(TConstArrayView<PCGMetadataEntryKey>(*EntryKeys)) : nullptr;
	};

	FPCGAttributeAccessorMethods Methods
	{
		.CreateAccessorKeysFunc = CreateAccessorKeysFunc,
		.CreateConstAccessorKeysFunc = CreateConstAccessorKeysFunc
	};

	return Methods;
}

void UPCGMultiDomainData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);

	FString ClassName = StaticClass()->GetPathName();
	Ar << ClassName;

	if (Metadata)
	{
		Metadata->AddToCrc(Ar, bFullDataCrc);
	}
}

bool UPCGMultiDomainData::HasCachedLastSelector() const
{
	return bHasCachedLastSelector || (Metadata && Metadata->GetAttributeCount() > 0);
}

FPCGAttributePropertyInputSelector UPCGMultiDomainData::GetCachedLastSelector() const
{
	if (bHasCachedLastSelector)
	{
		return CachedLastSelector;
	}

	FPCGAttributePropertyInputSelector TempSelector{};

	if (Metadata && Metadata->GetAttributeCount() > 0)
	{
		TempSelector.SetAttributeName(Metadata->GetLatestAttributeNameOrNone());
	}

	return TempSelector;
}

void UPCGMultiDomainData::SetLastSelector(const FPCGAttributePropertySelector& InSelector)
{
	if (InSelector.GetSelection() != EPCGAttributePropertySelection::Attribute
		|| InSelector.GetAttributeName() == PCGMetadataAttributeConstants::LastAttributeName
		|| InSelector.GetAttributeName() == PCGMetadataAttributeConstants::LastCreatedAttributeName
		|| InSelector.GetAttributeName() == PCGMetadataAttributeConstants::SourceAttributeName
		|| InSelector.GetAttributeName() == PCGMetadataAttributeConstants::SourceNameAttributeName)
	{
		return;
	}

	bHasCachedLastSelector = true;
	CachedLastSelector.ImportFromOtherSelector(InSelector);
}

UPCGMultiDomainData* UPCGMultiDomainData::DuplicateData(FPCGContext* Context, bool bInitializeMetadata) const
{
	UPCGMultiDomainData* NewData = FPCGContext::NewObject_AnyThread<UPCGMultiDomainData>(Context);
	if (bInitializeMetadata)
	{
		check(NewData && NewData->Metadata);
		NewData->Metadata->InitializeAsCopy(FPCGMetadataInitializeParams(Metadata));

		// A full copy keeps the same entry keys.
		NewData->Elements1EntryKeys = Elements1EntryKeys;
		NewData->Elements2EntryKeys = Elements2EntryKeys;
	}

	return NewData;
}

bool UPCGMultiDomainData::SupportsPartitioning(const FPCGMetadataDomainID DomainID) const
{
	return GetElementsEntryKeys(DomainID) != nullptr;
}

TArray<UPCGData*> UPCGMultiDomainData::ApplyPartition(const TArray<TArray<int32>>& InIndices, const FPCGMetadataDomainID DomainID, FPCGContext* InContext) const
{
	if (!ensure(SupportsPartitioning(DomainID)))
	{
		return {};
	}

	const FPCGMetadataDomainID PartitionDomainID = DomainID.IsDefault() ? GetDefaultMetadataDomainID() : DomainID;
	const FPCGMetadataDomainID OtherDomainID = (PartitionDomainID == PCGMultiDomainDataConstants::Elements1DomainID) ? PCGMultiDomainDataConstants::Elements2DomainID : PCGMultiDomainDataConstants::Elements1DomainID;

	const TArray<int64>& OriginalEntryKeys = *GetElementsEntryKeys(PartitionDomainID);
	const FPCGMetadataDomain* OriginalDomain = Metadata->GetConstMetadataDomain(PartitionDomainID);
	check(OriginalDomain);

	TArray<UPCGData*> PartitionedData;
	PartitionedData.Reserve(InIndices.Num());

	for (const TArray<int32>& Indices : InIndices)
	{
		if (Indices.IsEmpty())
		{
			continue;
		}

		TArray<PCGMetadataEntryKey> EntriesToCopy;
		EntriesToCopy.Reserve(Indices.Num());
		for (const int32 Index : Indices)
		{
			EntriesToCopy.Add(OriginalEntryKeys[Index]);
		}

		UPCGMultiDomainData* NewData = FPCGContext::NewObject_AnyThread<UPCGMultiDomainData>(InContext);
		PartitionedData.Add(NewData);

		// All the domains are fully copied, except the partitioned one that only keeps the entries of this partition.
		FPCGMetadataInitializeParams InitializeParams(Metadata);
		FPCGMetadataDomainInitializeParams& PartitionDomainParams = InitializeParams.DomainInitializeParams.Emplace_GetRef(PartitionDomainID, FPCGMetadataDomainInitializeParams(OriginalDomain)).Get<1>();
		PartitionDomainParams.OptionalEntriesToCopy.Emplace(PCGValueRangeHelpers::MakeConstValueRange(EntriesToCopy));
		NewData->Metadata->InitializeAsCopy(InitializeParams);

		// A partial copy re-indexes the entries from 0, in the order they were given.
		TArray<int64>& NewEntryKeys = *NewData->GetElementsEntryKeys(PartitionDomainID);
		NewEntryKeys.Reserve(Indices.Num());
		for (int32 i = 0; i < Indices.Num(); ++i)
		{
			NewEntryKeys.Add(i);
		}

		*NewData->GetElementsEntryKeys(OtherDomainID) = *GetElementsEntryKeys(OtherDomainID);
	}

	return PartitionedData;
}

bool UPCGMultiDomainData::SetDomainFromDomainID(const FPCGMetadataDomainID& InDomainID, FPCGAttributePropertySelector& InOutSelector) const
{
	if (InDomainID == PCGMultiDomainDataConstants::Elements1DomainID)
	{
		InOutSelector.SetDomainName(PCGMultiDomainDataConstants::Elements1DomainName, /*bResetExtraNames=*/false);
		return true;
	}
	else if (InDomainID == PCGMultiDomainDataConstants::Elements2DomainID)
	{
		InOutSelector.SetDomainName(PCGMultiDomainDataConstants::Elements2DomainName, /*bResetExtraNames=*/false);
		return true;
	}
	else
	{
		return Super::SetDomainFromDomainID(InDomainID, InOutSelector);
	}
}

FPCGMetadataDomainID UPCGMultiDomainData::GetMetadataDomainIDFromSelector(const FPCGAttributePropertySelector& InSelector) const
{
	const FName DomainName = InSelector.GetDomainName();
	if (DomainName == PCGMultiDomainDataConstants::Elements1DomainName)
	{
		return PCGMultiDomainDataConstants::Elements1DomainID;
	}
	else if (DomainName == PCGMultiDomainDataConstants::Elements2DomainName)
	{
		return PCGMultiDomainDataConstants::Elements2DomainID;
	}
	else
	{
		return Super::GetMetadataDomainIDFromSelector(InSelector);
	}
}

TConstArrayView<PCGMetadataEntryKey> UPCGMultiDomainData::GetConstElementsEntryKeys(const FPCGMetadataDomainID& InDomainID) const
{
	const TArray<int64>* EntryKeys = GetElementsEntryKeys(InDomainID);
	return EntryKeys ? TConstArrayView<PCGMetadataEntryKey>(*EntryKeys) : TConstArrayView<PCGMetadataEntryKey>();
}

void UPCGMultiDomainData::SetNumElements(const FPCGMetadataDomainID& InDomainID, int32 InNumElements)
{
	TArray<int64>* EntryKeys = GetElementsEntryKeys(InDomainID);
	FPCGMetadataDomain* Domain = Metadata->GetMetadataDomain(InDomainID);
	check(EntryKeys && Domain && InNumElements >= 0);

	const int32 PreviousNumElements = EntryKeys->Num();
	EntryKeys->SetNum(InNumElements);

	for (int32 i = PreviousNumElements; i < InNumElements; ++i)
	{
		(*EntryKeys)[i] = Domain->AddEntry();
	}
}

TArray<int64>* UPCGMultiDomainData::GetElementsEntryKeys(const FPCGMetadataDomainID& InDomainID)
{
	if (InDomainID.IsDefault() || InDomainID == PCGMultiDomainDataConstants::Elements1DomainID)
	{
		return &Elements1EntryKeys;
	}
	else if (InDomainID == PCGMultiDomainDataConstants::Elements2DomainID)
	{
		return &Elements2EntryKeys;
	}
	else
	{
		return nullptr;
	}
}

const TArray<int64>* UPCGMultiDomainData::GetElementsEntryKeys(const FPCGMetadataDomainID& InDomainID) const
{
	return const_cast<UPCGMultiDomainData*>(this)->GetElementsEntryKeys(InDomainID);
}

FPCGMultiDomainDataAccessorScope::FPCGMultiDomainDataAccessorScope()
{
	FPCGAttributeAccessorFactory::GetMutableInstance().RegisterMethods<UPCGMultiDomainData>(UPCGMultiDomainData::GetAccessorMethods());
}

FPCGMultiDomainDataAccessorScope::~FPCGMultiDomainDataAccessorScope()
{
	FPCGAttributeAccessorFactory::GetMutableInstance().UnregisterMethods<UPCGMultiDomainData>();
}
