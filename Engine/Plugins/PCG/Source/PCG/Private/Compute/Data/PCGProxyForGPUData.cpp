// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/Data/PCGProxyForGPUData.h"

#include "PCGModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGProxyForGPUData)

PCG_DEFINE_TYPE_INFO(FPCGDataTypeInfoProxyForGPU, UPCGProxyForGPUData)

void UPCGProxyForGPUData::Initialize(TSharedPtr<FPCGProxyForGPUDataCollection> InDataCollection, int InDataIndexInCollection)
{
	DataCollectionOnGPU = InDataCollection;
	DataIndexInCollection = InDataIndexInCollection;
}

void UPCGProxyForGPUData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);

	// This data does not have a bespoke CRC implementation so just use the unique object instance UID.
	AddUIDToCrc(Ar);
}

void UPCGProxyForGPUData::ReleaseTransientResources(const TCHAR* InReason)
{
#ifdef PCG_DATA_USAGE_LOGGING
	UE_LOG(LogPCG, Warning, TEXT("Releasing GPU data for '%s' due to %s"), *GetName(), InReason ? InReason : TEXT("NOREASON"));
#endif

	DataCollectionOnGPU.Reset();
}

EPCGDataType UPCGProxyForGPUData::GetUnderlyingDataType() const
{
	return GetUnderlyingDataTypeId().AsLegacyType();
}

FPCGDataTypeBaseId UPCGProxyForGPUData::GetUnderlyingDataTypeId() const
{
	if (TSharedPtr<const FPCGProxyForGPUDataCollection> DataCollectionGPU = GetGPUInfo())
	{
		if (const TSharedPtr<const FPCGDataCollectionDesc> DataCollectionDesc = DataCollectionGPU->GetDescription())
		{
			return DataCollectionDesc->DataDescs[DataIndexInCollection].GetType().GetId();
		}
	}

	return FPCGDataTypeBaseId{};
}

TSharedPtr<const FPCGProxyForGPUDataCollection> UPCGProxyForGPUData::GetInputDataCollectionInfo() const
{
	return DataCollectionOnGPU;
}

FIntVector4 UPCGProxyForGPUData::GetElementCount() const
{
	if (TSharedPtr<const FPCGProxyForGPUDataCollection> DataCollectionGPU = GetGPUInfo())
	{
		if (const TSharedPtr<const FPCGDataCollectionDesc> DataCollectionDesc = DataCollectionGPU->GetDescription())
		{
			return DataCollectionDesc->DataDescs[DataIndexInCollection].GetElementCount();
		}
	}

	return FIntVector4::ZeroValue;
}

bool UPCGProxyForGPUData::GetDescription(FPCGDataDesc& OutDescription) const
{
	if (TSharedPtr<const FPCGProxyForGPUDataCollection> DataCollectionGPU = GetGPUInfo())
	{
		if (const TSharedPtr<const FPCGDataCollectionDesc> DataCollectionDesc = DataCollectionGPU->GetDescription())
		{
			OutDescription = DataCollectionDesc->DataDescs[DataIndexInCollection];
			return true;
		}
	}

	return false;
}

UPCGProxyForGPUData::FReadbackResult UPCGProxyForGPUData::GetCPUData(FPCGContext* InContext) const
{
	TSharedPtr<FPCGProxyForGPUDataCollection> DataOnGPU = GetGPUInfoMutable();
	if (!DataOnGPU)
	{
		UE_LOG(LogPCG, Error, TEXT("Data collection lost! Enabling the define PCG_DATA_USAGE_LOGGING may help to identify when resource was released."));

		return FReadbackResult{ .bComplete = true };
	}

	FPCGTaggedData ResultData;
	if (!DataOnGPU->GetCPUData(InContext, DataIndexInCollection, ResultData))
	{
		return FReadbackResult{ .bComplete = false };
	}

	return FReadbackResult{ .bComplete = true, .TaggedData = MoveTemp(ResultData) };
}

TSharedPtr<const FPCGProxyForGPUDataCollection> UPCGProxyForGPUData::GetGPUInfo() const
{
	return GetGPUInfoMutable();
}

TSharedPtr<FPCGProxyForGPUDataCollection> UPCGProxyForGPUData::GetGPUInfoMutable() const
{
	if (!DataCollectionOnGPU || !DataCollectionOnGPU->GetDescription())
	{
		ensureMsgf(false, TEXT("Data %s: GPU data collection lost. Enabling the define 'PCG_DATA_USAGE_LOGGING' may help to identify when resource was released."), *GetName());
		return nullptr;
	}
	else if (!DataCollectionOnGPU->GetDescription()->DataDescs.IsValidIndex(DataIndexInCollection))
	{
		ensureMsgf(false, TEXT("Data %s: DataIndexInCollection (%d) was out of range [0, %d)."), *GetName(), DataIndexInCollection, DataCollectionOnGPU->GetDescription()->DataDescs.Num());
		return nullptr;
	}

	return DataCollectionOnGPU;
}
