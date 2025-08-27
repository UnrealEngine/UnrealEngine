// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/Elements/PCGTransformPointsKernel.h"

#include "PCGContext.h"
#include "Elements/PCGTransformPoints.h"
#include "Graph/PCGGPUGraphCompilationContext.h"
#include "Compute/Elements/PCGComputeGraphElement.h"
#include "Compute/DataInterfaces/Elements/PCGTransformPointsDataInterface.h"

#include "ShaderCompilerCore.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGTransformPointsKernel)

#define LOCTEXT_NAMESPACE "PCGTransformPointsKernel"

bool UPCGTransformPointsKernel::ComputeOutputBindingDataDesc(const UPCGComputeGraph* InGraph, FName InOutputPinLabel, UPCGDataBinding* InBinding, FPCGDataCollectionDesc& OutDataDesc) const
{
	check(InGraph);
	check(InBinding);

	// Code assumes single output pin.
	if (!ensure(InOutputPinLabel == PCGPinConstants::DefaultOutputLabel))
	{
		return false;
	}

	const FPCGKernelPin SourceKernelPin(KernelIndex, PCGPinConstants::DefaultInputLabel, /*bIsInput=*/true);
	ensure(InBinding->ComputeKernelPinDataDesc(SourceKernelPin, &OutDataDesc));
	
	const UPCGTransformPointsSettings* Settings = CastChecked<UPCGTransformPointsSettings>(GetSettings());
	if (!ensure(Settings))
	{
		return false;
	}

	// Allocate properties if needed
	for (FPCGDataDesc& DataDesc : OutDataDesc.DataDescs)
	{
		DataDesc.AllocateProperties(Settings->GetPropertiesToAllocate());
	}

	return true;
}

int UPCGTransformPointsKernel::ComputeThreadCount(const UPCGDataBinding* InBinding) const
{
	const FPCGDataCollectionDesc* OutputPinDesc = InBinding->GetCachedKernelPinDataDesc(this, PCGPinConstants::DefaultOutputLabel, /*bIsInput=*/false);
	return ensure(OutputPinDesc) ? OutputPinDesc->ComputeTotalElementCount() : 0;
}

#if WITH_EDITOR
void UPCGTransformPointsKernel::CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const
{
	Super::CreateAdditionalInputDataInterfaces(InOutContext, InObjectOuter, OutDataInterfaces);

	TObjectPtr<UPCGTransformPointsDataInterface> NodeDI = InOutContext.NewObject_AnyThread<UPCGTransformPointsDataInterface>(InObjectOuter);
	NodeDI->ProducerKernel = this;

	OutDataInterfaces.Add(NodeDI);
}
#endif

void UPCGTransformPointsKernel::GetInputPins(TArray<FPCGPinProperties>& OutPins) const
{
	OutPins.Emplace(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point);
}

void UPCGTransformPointsKernel::GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const
{
	OutPins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point);
}

#undef LOCTEXT_NAMESPACE
