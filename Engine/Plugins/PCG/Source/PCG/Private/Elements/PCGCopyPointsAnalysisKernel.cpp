// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGCopyPointsAnalysisKernel.h"

#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGModule.h"
#include "Compute/PCGComputeGraph.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGPinPropertiesGPU.h"
#include "Compute/DataInterfaces/Elements/PCGCopyPointsAnalysisDataInterface.h"
#include "Compute/Elements/PCGComputeGraphElement.h"
#include "Elements/PCGCopyPoints.h"
#include "Elements/PCGCopyPointsKernelShared.h"
#include "Graph/PCGGPUGraphCompilationContext.h"

#include "ShaderCompilerCore.h"
#include "Engine/StaticMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGCopyPointsAnalysisKernel)

#define LOCTEXT_NAMESPACE "PCGCopyPointsAnalysisKernel"

void UPCGCopyPointsAnalysisKernel::Initialize(const UPCGCopyPointsSettings* InSettings, bool bLogDescriptions)
{
	Super::Initialize(bLogDescriptions);

	Settings = InSettings;
}

const UPCGSettings* UPCGCopyPointsAnalysisKernel::GetSettings() const
{
	return Settings;
}

bool UPCGCopyPointsAnalysisKernel::IsKernelValid(FPCGContext* InContext, bool bQuiet) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGCopyPointsAnalysisKernel::IsKernelValid);
	const UPCGCopyPointsSettings* CopyPointSettings = Cast<UPCGCopyPointsSettings>(Settings);

	if (!Super::IsKernelValid(InContext, bQuiet) || !ensure(CopyPointSettings))
	{
		return false;
	}

	if (!ValidatePCGNode(InContext, bQuiet, CopyPointSettings))
	{
		return false;
	}

	if (!InContext || !InContext->IsComputeContext())
	{
		return true;
	}

	const FPCGComputeGraphContext* Context = static_cast<FPCGComputeGraphContext*>(InContext);

	return PCGCopyPointsKernel::IsKernelValid(this, CopyPointSettings, Context, bQuiet);
}

bool UPCGCopyPointsAnalysisKernel::ComputeOutputBindingDataDesc(const UPCGComputeGraph* InGraph, FName InOutputPinLabel, const UPCGDataBinding* InBinding, FPCGDataCollectionDesc& OutDataDesc) const
{
	check(InGraph);
	check(InBinding);

	// Code assumes single output pin.
	if (!ensure(InOutputPinLabel == PCGPinConstants::DefaultOutputLabel))
	{
		return false;
	}

	FPCGDataCollectionDesc SourcesDesc, TargetsDesc;
	ensure(InBinding->GetKernelPinDataDesc_GameThread(this, PCGCopyPointsConstants::SourcePointsLabel, /*bIsInput=*/true, SourcesDesc));
	ensure(InBinding->GetKernelPinDataDesc_GameThread(this, PCGCopyPointsConstants::TargetPointsLabel, /*bIsInput=*/true, TargetsDesc));

	const uint32 NumSourceDatas = SourcesDesc.DataDescs.Num();
	const uint32 NumTargetDatas = TargetsDesc.DataDescs.Num();

	// Output: a single attribute set with a single attribute true/false value per NumSource*NumTarget possible outputs.
	FPCGDataCollectionDesc OutDesc;

	FPCGDataDesc& DataDesc = OutDesc.DataDescs.Emplace_GetRef();
	DataDesc.Type = EPCGDataType::Param;

	const UPCGCopyPointsSettings* CopyPointSettings = CastChecked<UPCGCopyPointsSettings>(Settings);

	if (CopyPointSettings->bCopyEachSourceOnEveryTarget)
	{
		DataDesc.ElementCount = NumSourceDatas * NumTargetDatas;
	}
	else
	{
		// Validation should have ensured already that these are valid: (S, T) = (N, N), (N, 1) or (1, N).
		DataDesc.ElementCount = FMath::Max(NumSourceDatas, NumTargetDatas);
	}

	FPCGKernelAttributeKey SelectedFlagAttributeKey = FPCGKernelAttributeKey(PCGCopyPointsConstants::SelectedFlagAttributeName, EPCGKernelAttributeType::Bool);
	DataDesc.AddAttribute(SelectedFlagAttributeKey, InBinding);

	OutDataDesc = MoveTemp(OutDesc);

	return true;
}

int UPCGCopyPointsAnalysisKernel::ComputeThreadCount(const UPCGDataBinding* InBinding) const
{
	int ThreadCount = 0;

	FPCGDataCollectionDesc OutputPinDesc;
	if (ensure(InBinding->GetKernelPinDataDesc_GameThread(this, PCGPinConstants::DefaultOutputLabel, /*bIsInput=*/false, OutputPinDesc)))
	{
		for (const FPCGDataDesc& DataDesc : OutputPinDesc.DataDescs)
		{
			ThreadCount += DataDesc.ElementCount;
		}
	}

	return ThreadCount;
}

#if WITH_EDITOR
FString UPCGCopyPointsAnalysisKernel::GetCookedSource(const UPCGComputeGraph* InComputeGraph) const
{
	FString TemplateFile;
	ensure(LoadShaderSourceFile(TEXT("/Plugin/PCG/Private/Elements/PCGCopyPointsAnalysis.usf"), EShaderPlatform::SP_PCD3D_SM5, &TemplateFile, nullptr));
	return TemplateFile;
}

void UPCGCopyPointsAnalysisKernel::CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const
{
	Super::CreateAdditionalInputDataInterfaces(InOutContext, InObjectOuter, OutDataInterfaces);

	TObjectPtr<UPCGCopyPointsAnalysisDataInterface> NodeDI = InOutContext.NewObject_AnyThread<UPCGCopyPointsAnalysisDataInterface>(InObjectOuter);
	NodeDI->ProducerKernel = this;

	OutDataInterfaces.Add(NodeDI);
}
#endif

void UPCGCopyPointsAnalysisKernel::GetKernelAttributeKeys(TArray<FPCGKernelAttributeKey>& OutKeys) const
{
	// Register the attribute this node creates.
	OutKeys.AddUnique(FPCGKernelAttributeKey(PCGCopyPointsConstants::SelectedFlagAttributeName, EPCGKernelAttributeType::Bool));
}

void UPCGCopyPointsAnalysisKernel::GetInputPins(TArray<FPCGPinProperties>& OutPins) const
{
	OutPins.Emplace(PCGCopyPointsConstants::SourcePointsLabel, EPCGDataType::Point);
	OutPins.Emplace(PCGCopyPointsConstants::TargetPointsLabel, EPCGDataType::Point);
}

void UPCGCopyPointsAnalysisKernel::GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const
{
	OutPins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point);
}

#undef LOCTEXT_NAMESPACE
