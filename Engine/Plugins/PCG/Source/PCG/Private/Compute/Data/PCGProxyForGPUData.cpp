// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/Data/PCGProxyForGPUData.h"

#include "PCGModule.h"
#include "Compute/Packing/PCGDataCollectionPacking.h"
#include "Helpers/PCGAsync.h"

#include "RHIGPUReadback.h"
#include "RenderGraphResources.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGProxyForGPUData)

#define LOCTEXT_NAMESPACE "PCGProxyForGPUData"

PCG_DEFINE_TYPE_INFO(FPCGDataTypeInfoProxyForGPU, UPCGProxyForGPUData)

#if WITH_EDITOR
static TAutoConsoleVariable<bool> CVarWarnOnGPUReadbacks(
	TEXT("pcg.Graph.GPU.WarnOnGPUReadbacks"),
	false,
	TEXT("Emits warnings on nodes which trigger a readback of data from GPU to CPU."));
#endif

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
	UE_LOGF(LogPCG, Warning, "Releasing GPU data for '%ls' due to %ls", *GetName(), InReason ? InReason : TEXT("NOREASON"));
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
			return DataCollectionDesc->GetDataDescriptions()[DataIndexInCollection].GetType().GetId();
		}
	}

	return FPCGDataTypeBaseId{};
}

FIntVector4 UPCGProxyForGPUData::GetNumElements() const
{
	if (TSharedPtr<const FPCGProxyForGPUDataCollection> DataCollectionGPU = GetGPUInfo())
	{
		if (TSharedPtr<const FPCGDataCollectionDesc> Desc = DataCollectionGPU->GetDescription())
		{
			if (Desc->GetDataDescriptions().IsValidIndex(DataIndexInCollection))
			{
				return Desc->GetDataDescriptions()[DataIndexInCollection].GetElementCount();
			}
		}
	}

	return FIntVector4::ZeroValue;
}

TSharedPtr<const FPCGProxyForGPUDataCollection> UPCGProxyForGPUData::GetInputDataCollectionInfo() const
{
	return DataCollectionOnGPU;
}

int UPCGProxyForGPUData::GetDataIndexInCollection() const
{
	return DataIndexInCollection;
}

FIntVector4 UPCGProxyForGPUData::GetElementCount() const
{
	if (TSharedPtr<const FPCGProxyForGPUDataCollection> DataCollectionGPU = GetGPUInfo())
	{
		if (const TSharedPtr<const FPCGDataCollectionDesc> DataCollectionDesc = DataCollectionGPU->GetDescription())
		{
			return DataCollectionDesc->GetDataDescriptions()[DataIndexInCollection].GetElementCount();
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
			OutDescription = DataCollectionDesc->GetDataDescriptions()[DataIndexInCollection];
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
		UE_LOGF(LogPCG, Error, "Data collection lost! Enabling the define PCG_DATA_USAGE_LOGGING may help to identify when resource was released.");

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
	else if (!DataCollectionOnGPU->GetDescription()->GetDataDescriptions().IsValidIndex(DataIndexInCollection))
	{
		ensureMsgf(false, TEXT("Data %s: DataIndexInCollection (%d) was out of range [0, %d)."), *GetName(), DataIndexInCollection, DataCollectionOnGPU->GetDescription()->GetDataDescriptions().Num());
		return nullptr;
	}

	return DataCollectionOnGPU;
}

FPCGProxyForGPUDataCollection::FPCGProxyForGPUDataCollection(TRefCountPtr<FRDGPooledBuffer> InHeaderBuffer, uint32 InHeaderBufferSizeBytes, TRefCountPtr<FRDGPooledBuffer> InDataBuffer, uint64 InDataBufferSizeBytes, TSharedPtr<const FPCGDataCollectionDesc> InDescription, const TArray<FString>& InStringTable)
	: HeaderBuffer(InHeaderBuffer)
	, HeaderBufferSizeBytes(InHeaderBufferSizeBytes)
	, DataBuffer(InDataBuffer)
	, DataBufferSizeBytes(InDataBufferSizeBytes)
	, Description(InDescription)
	, StringTable(InStringTable)
{
}

bool FPCGProxyForGPUDataCollection::GetCPUData(FPCGContext* InContext, int32 InDataIndex, FPCGTaggedData& OutData)
{
	PCG::TScopeLock Lock(ReadbackLock);

	if (bReadbackDataProcessed)
	{
		OutData = ReadbackData.IsValidIndex(InDataIndex) ? ReadbackData[InDataIndex] : FPCGTaggedData();
		return true;
	}

	if (!HeaderReadbackRequest && !DataReadbackRequest && !bReadbackDataArrived)
	{
#if WITH_EDITOR
		if (CVarWarnOnGPUReadbacks.GetValueOnAnyThread())
		{
			PCGLog::LogWarningOnGraph(LOCTEXT("PerformingReadback", "Performing readback"), InContext);
		}
#endif

		HeaderReadbackRequest = MakeShared<FRHIGPUBufferReadback>(TEXT("FPCGProxyForGPUDataCollection_HeaderReadback"));
		DataReadbackRequest = MakeShared<FRHIGPUBufferReadback>(TEXT("FPCGProxyForGPUDataCollection_DataReadback"));

		ENQUEUE_RENDER_COMMAND(ReadbackDataCollection)([WeakThis=AsWeak(), HeaderReadbackRequest=HeaderReadbackRequest, DataReadbackRequest=DataReadbackRequest, HeaderBuffer=HeaderBuffer, HeaderBufferSizeBytes=HeaderBufferSizeBytes, DataBuffer=DataBuffer, DataBufferSizeBytes=DataBufferSizeBytes](FRHICommandListImmediate& RHICmdList)
		{
			LLM_SCOPE_BYTAG(PCG);

			HeaderReadbackRequest->EnqueueCopy(RHICmdList, HeaderBuffer->GetRHI());
			DataReadbackRequest->EnqueueCopy(RHICmdList, DataBuffer->GetRHI());

			auto ExecuteAsync = [](auto&& RunnerFunc) -> void
			{
				if (IsInActualRenderingThread())
				{
					AsyncTask(ENamedThreads::ActualRenderingThread, [RunnerFunc]()
					{
						RunnerFunc(RunnerFunc);
					});
				}
				else
				{
					ExecuteOnGameThread(UE_SOURCE_LOCATION, [RunnerFunc]()
					{
						RunnerFunc(RunnerFunc);
					});
				}
			};

			auto RunnerFunc = [WeakThis, HeaderReadbackRequest, DataReadbackRequest, HeaderBufferSizeBytes, DataBufferSizeBytes, ExecuteAsync](auto&& RunnerFunc) -> void
			{
				LLM_SCOPE_BYTAG(PCG);

				if (TSharedPtr<FPCGProxyForGPUDataCollection> This = WeakThis.Pin())
				{
					if (HeaderReadbackRequest->IsReady() && DataReadbackRequest->IsReady())
					{
						if (void* RawHeaderData = HeaderReadbackRequest->Lock(HeaderBufferSizeBytes))
						{
							This->RawHeaderReadbackData.SetNumUninitialized(HeaderBufferSizeBytes);
							FMemory::Memcpy(This->RawHeaderReadbackData.GetData(), RawHeaderData, HeaderBufferSizeBytes);
						}
						HeaderReadbackRequest->Unlock();

						if (DataBufferSizeBytes > 0)
						{
							if (void* RawDataData = DataReadbackRequest->Lock(DataBufferSizeBytes))
							{
								This->RawDataReadbackData.SetNumUninitialized(DataBufferSizeBytes);
								FMemory::Memcpy(This->RawDataReadbackData.GetData(), RawDataData, DataBufferSizeBytes);
							}
							DataReadbackRequest->Unlock();
						}

						This->bReadbackDataArrived = true;
					}
					else
					{
						ExecuteAsync(RunnerFunc);
					}
				}
			};

			ExecuteAsync(RunnerFunc);

		});
	}

	if (!bReadbackDataArrived)
	{
		OutData = FPCGTaggedData();
		return false;
	}

	HeaderReadbackRequest.Reset();
	DataReadbackRequest.Reset();

	bReadbackDataProcessed = true;

	if (!RawHeaderReadbackData.IsEmpty())
	{
		FPCGDataCollection DataFromGPU;
		const EPCGUnpackDataCollectionResult Result = PCGDataCollectionPackingHelpers::UnpackDataCollection(InContext, Description, RawHeaderReadbackData, RawDataReadbackData, /*OutputPinLabelAlias*/NAME_None, StringTable, DataFromGPU);

		RawHeaderReadbackData.Empty();
		RawDataReadbackData.Empty();

		if (Result != EPCGUnpackDataCollectionResult::Success)
		{
			OutData = FPCGTaggedData();
			return true;
		}

		ReadbackData.Reset();
		ReadbackDataRefs.Reset();

		for (const FPCGTaggedData& TaggedData : DataFromGPU.TaggedData)
		{
			ReadbackData.Add(TaggedData);
			ReadbackDataRefs.Add(TStrongObjectPtr<const UPCGData>(TaggedData.Data));
		}
	}

	OutData = ReadbackData.IsValidIndex(InDataIndex) ? ReadbackData[InDataIndex] : FPCGTaggedData();
	return true;
}

#undef LOCTEXT_NAMESPACE
