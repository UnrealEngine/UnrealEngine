// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/DataInterfaces/PCGDataCollectionUploadDataInterface.h"

#include "PCGEdge.h"
#include "PCGModule.h"
#include "PCGNode.h"
#include "PCGSettings.h"
#include "PCGSubsystem.h"
#include "PCGDataCollectionAdaptorCS.h"
#include "Compute/PCGComputeCommon.h"
#include "Compute/PCGComputeGraph.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGDataUploadAdaptor.h"
#include "Compute/Data/PCGProxyForGPUData.h"

#include "RenderCaptureInterface.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"
#include "RenderGraphUtils.h"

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

bool UPCGDataProviderDataCollectionUpload::PrepareForExecute_GameThread(const UPCGDataBinding* InBinding)
{
	return !DataAdaptor || DataAdaptor->PrepareData_GameThread(InBinding);
}

FComputeDataProviderRenderProxy* UPCGDataProviderDataCollectionUpload::GetRenderProxy()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGDataProviderDataCollectionUpload::GetRenderProxy);

	FPCGDataProviderDataCollectionUploadProxy* Proxy = new FPCGDataProviderDataCollectionUploadProxy(DataAdaptor, this, PinDesc, DownstreamInputPinLabels, OutputPinLabel, OutputPinLabelAlias, ExportMode, bExposeElementCounters);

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
	EPCGExportMode InExportMode,
	bool bInExposeElementCounters)
	: FPCGDataCollectionDataProviderProxy(InDataProvider, InPinDesc, InExportMode, bInExposeElementCounters, InOutputPinLabel, InOutputPinLabelAlias)
	, DataAdaptor(InDataAdaptor)
	, DownstreamInputPinLabels(InDownstreamInputPinLabels)
{
}

void FPCGDataProviderDataCollectionUploadProxy::AllocateResources(FRDGBuilder& GraphBuilder, FAllocationData const& InAllocationData)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGDataProviderDataCollectionUploadProxy::AllocateResources);

	{
		const TCHAR* DebugName =
#if WITH_EDITOR
			*BufferName;
#else
			TEXT("PCGDataCollectionUpload");
#endif

		Buffer = DataAdaptor->GetBuffer_RenderThread(GraphBuilder, ExportMode, DebugName);
		BufferUAV = GraphBuilder.CreateUAV(Buffer);
	}

	{
		const TCHAR* DebugName =
#if WITH_EDITOR
			*CountersBufferName;
#else
			TEXT("PCGDataCollectionUpload_Counters");
#endif

		// Ensure we always allocate at least 1 element so we have something to bind.
		const uint32 NumCounters = bExposeElementCounters ? FMath::Max(PinDesc.DataDescs.Num(), 1) : 1;

		FRDGBufferDesc CountersDesc = FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), NumCounters);
		CountersDesc.Usage |= BUF_SourceCopy;

		Counters = GraphBuilder.CreateBuffer(CountersDesc, DebugName);
		CountersUAV = GraphBuilder.CreateUAV(Counters);

		// A single counter, or a small number of counters, will be a very common case.
		if (NumCounters <= 4)
		{
			GraphBuilder.QueueBufferUpload(Counters, &FUintVector4::ZeroValue, NumCounters * sizeof(uint32));
		}
		else
		{
			TArray<uint32> Zeroes;
			Zeroes.SetNumZeroed(NumCounters);

			GraphBuilder.QueueBufferUpload(Counters, Zeroes.GetData(), Zeroes.Num() * Zeroes.GetTypeSize());
		}
	}
}
