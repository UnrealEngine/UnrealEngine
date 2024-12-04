// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/DataInterfaces/PCGDataCollectionUploadDataInterface.h"

#include "PCGEdge.h"
#include "PCGModule.h"
#include "PCGNode.h"
#include "PCGSettings.h"
#include "PCGSubsystem.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGComputeGraph.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/Data/PCGProxyForGPUData.h"

#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"

/** A helper to ingest incoming data objects and pass the required data to the data interface. */
class FPCGDataUploadAdaptor
{
public:
	FPCGDataUploadAdaptor(UPCGDataBinding* InDataBinding, const FPCGDataCollectionDesc& InPinDesc, FName InPinLabel)
	{
		PinDesc = InPinDesc;
		PinLabel = InPinLabel;
		DataBinding = InDataBinding;

		// Are all our data items coming direct from GPU - and importantly are a complete, single data collection?
		bool bMultipleBuffersEncountered = false;
		TSharedPtr<const FPCGProxyForGPUDataCollection> UniqueDataCollection;
		for (int InputDataIndex = 0; InputDataIndex < DataBinding->InputDataCollection.TaggedData.Num(); ++InputDataIndex)
		{
			const UPCGProxyForGPUData* DataGPU = Cast<UPCGProxyForGPUData>(DataBinding->InputDataCollection.TaggedData[InputDataIndex].Data);
			if (!DataGPU)
			{
				// Encountered CPU data, no reuse for now.
				// TODO: Support multiple input buffers and only upload required data.
				UniqueDataCollection.Reset();
				break;
			}

			TSharedPtr<const FPCGProxyForGPUDataCollection> InputDataCollection = DataGPU->GetInputDataCollectionInfo();

			if (!InputDataCollection)
			{
				UE_LOG(LogPCG, Error, TEXT("No reuse: Missing data collection buffer!"));

				UniqueDataCollection.Reset();
				break;
			}

			if (DataGPU->GetDataIndexInCollection() != InputDataIndex)
			{
				// Out of order data items, no reuse for now.
				// TODO: support indirection of data items.
				UniqueDataCollection.Reset();
				break;
			}

			if (UniqueDataCollection)
			{
				if (UniqueDataCollection != InputDataCollection)
				{
					// Multiple buffer items, no reuse for now.
					// TODO: Support multiple input buffers.
					UniqueDataCollection.Reset();
					break;
				}
			}
			else
			{
				UniqueDataCollection = InputDataCollection;
			}
		}

		if (UniqueDataCollection && UniqueDataCollection->GetDescription().DataDescs.Num() != DataBinding->InputDataCollection.TaggedData.Num())
		{
			// We're not using all the data items from the buffer, no reuse for now.
			// TODO: Support indirection of data items.
			UniqueDataCollection.Reset();
		}

		if (UniqueDataCollection)
		{
			ExternalBufferForReuse = UniqueDataCollection->GetBuffer();
		}
	}

	/** Do any preparation work such as data readbacks. Returns true when preparation is complete. */
	bool PrepareData_GameThread()
	{
		check(IsInGameThread());

		if (!ExternalBufferForReuse)
		{
			UPCGDataBinding* Binding = DataBinding.Get();
			if (!Binding)
			{
				return true;
			}

			const uint64 BufferSize = PinDesc.ComputePackedSizeBytes();
			if (PCGComputeHelpers::IsBufferSizeTooLarge(BufferSize))
			{
				return true;
			}

			bool bAllDataReady = true;

			for (FPCGTaggedData& Data : Binding->InputDataCollection.TaggedData)
			{
				if (const UPCGProxyForGPUData* Proxy = Cast<UPCGProxyForGPUData>(Data.Data))
				{
					UPCGProxyForGPUData::FReadbackResult Result = Proxy->GetCPUData(nullptr);
					if (!Result.bComplete)
					{
						bAllDataReady = false;
					}
					else
					{
						Data.Data = Result.Data;
					}
				}
			}

			if (!bAllDataReady)
			{
				return false;
			}

			PinDesc.PackDataCollection(Binding->InputDataCollection, PinLabel, Binding->GetStringTable(), PackedDataCollection);
		}

		return true;
	}

	/** Gets the buffer that can then be used to read the data in kernels. */
	FRDGBufferRef GetBuffer(FRDGBuilder& InGraphBuilder, EPCGExportMode InExportMode, const TCHAR* InBufferDebugName)
	{
		FRDGBufferRef Buffer = nullptr;

		if (ExternalBufferForReuse)
		{
			ensure(PackedDataCollection.IsEmpty());

			Buffer = InGraphBuilder.RegisterExternalBuffer(ExternalBufferForReuse);
		}
		else
		{
			FRDGBufferDesc Desc = FRDGBufferDesc::CreateByteAddressDesc(sizeof(uint32) * PackedDataCollection.Num());
			if (InExportMode != EPCGExportMode::NoExport)
			{
				// We don't know for sure whether buffer will be read back or not, so need to flag the possibility if the buffer will be passed downstream.
				Desc.Usage |= BUF_SourceCopy;
			}

			Buffer = InGraphBuilder.CreateBuffer(Desc, InBufferDebugName);

			InGraphBuilder.QueueBufferUpload(Buffer, PackedDataCollection.GetData(), PackedDataCollection.Num() * PackedDataCollection.GetTypeSize(), ERDGInitialDataFlags::None);
		}

		return Buffer;
	}

private:
	TRefCountPtr<FRDGPooledBuffer> ExternalBufferForReuse;

	TWeakObjectPtr<UPCGDataBinding> DataBinding;

	FPCGDataCollectionDesc PinDesc;

	FName PinLabel;

	/** If data cannot be reused from GPU, will be packed into this buffer prior to upload. */
	TArray<uint32> PackedDataCollection;
};

UComputeDataProvider* UPCGDataCollectionUploadDataInterface::CreateDataProvider(TObjectPtr<UObject> InBinding, uint64 InInputMask, uint64 InOutputMask) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGDataCollectionUploadDataInterface::CreateDataProvider);
	UPCGDataBinding* Binding = CastChecked<UPCGDataBinding>(InBinding);

	UPCGDataProviderDataCollectionUpload* Provider = NewObject<UPCGDataProviderDataCollectionUpload>();
	Provider->Binding = Binding;

	// Pick the data items from input data collection using any of the compute graph element virtual input pin labels.
	check(!DownstreamInputPinLabelAliases.IsEmpty());

	if (ProducerSettings && Cast<UPCGNode>(ProducerSettings->GetOuter()))
	{
		ensure(Binding->GetOutputPinDataDesc_GameThread(OutputPinLabel, ProducerSettings, Provider->PinDesc));
	}
	else
	{
		Provider->PinDesc = FPCGDataCollectionDesc::BuildFromInputDataCollectionAndInputPinLabel(
			Binding->InputDataCollection,
			DownstreamInputPinLabelAliases[0],
			Binding);
	}

	Provider->DownstreamInputPinLabels = DownstreamInputPinLabelAliases;

	check(!DownstreamInputPinLabelAliases.IsEmpty());
	Provider->DataAdaptor = MakeShared<FPCGDataUploadAdaptor>(Binding, Provider->PinDesc, DownstreamInputPinLabelAliases[0]);

	return Provider;
}

bool UPCGDataProviderDataCollectionUpload::PrepareForExecute_GameThread()
{
	return !DataAdaptor || DataAdaptor->PrepareData_GameThread();
}

FComputeDataProviderRenderProxy* UPCGDataProviderDataCollectionUpload::GetRenderProxy()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGDataProviderDataCollectionUpload::GetRenderProxy);

	FPCGDataProviderDataCollectionUploadProxy* Proxy = new FPCGDataProviderDataCollectionUploadProxy(DataAdaptor, this, PinDesc, DownstreamInputPinLabels, OutputPinLabel, OutputPinLabelAlias, ExportMode);

#if WITH_EDITOR
	if (const UPCGNode* Node = Cast<UPCGNode>(ProducerSettings ? ProducerSettings->GetOuter() : nullptr))
	{
		Proxy->SetBufferName(FString::Format(TEXT("PCG_UDC_{0}_{1}"), { Node->GetNodeTitle(EPCGNodeTitleType::ListView).ToString(), OutputPinLabel.ToString() }));
	}
	else
	{
		Proxy->SetBufferName(TEXT("PCG_UDC"));
	}
#endif

	return Proxy;
}

FPCGDataProviderDataCollectionUploadProxy::FPCGDataProviderDataCollectionUploadProxy(
	TSharedPtr<FPCGDataUploadAdaptor> InDataAdaptor,
	TWeakObjectPtr<UPCGDataCollectionDataProvider> InDataProvider,
	const FPCGDataCollectionDesc& InPinDesc,
	const TArray<FName>& InDownstreamInputPinLabels,
	FName InOutputPinLabel,
	FName InOutputPinLabelAlias,
	EPCGExportMode InExportMode)
	: FPCGDataCollectionDataProviderProxy(InDataProvider, InPinDesc, InExportMode, InOutputPinLabel, InOutputPinLabelAlias)
	, DataAdaptor(InDataAdaptor)
	, DownstreamInputPinLabels(InDownstreamInputPinLabels)
{
}

void FPCGDataProviderDataCollectionUploadProxy::AllocateResources(FRDGBuilder& GraphBuilder, FAllocationData const& InAllocationData)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGDataProviderDataCollectionUploadProxy::AllocateResources);

	const TCHAR* DebugName =
#if WITH_EDITOR
		*BufferName;
#else
		TEXT("PCGDataCollectionUploadBuffer");
#endif

	Buffer = DataAdaptor->GetBuffer(GraphBuilder, ExportMode, DebugName);
	BufferUAV = GraphBuilder.CreateUAV(Buffer);
}
