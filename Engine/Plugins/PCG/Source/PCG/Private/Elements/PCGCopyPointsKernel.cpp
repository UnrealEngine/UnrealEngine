// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGCopyPointsKernel.h"

#include "PCGContext.h"
#include "PCGModule.h"
#include "Compute/PCGComputeGraph.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/DataInterfaces/Elements/PCGCopyPointsDataInterface.h"
#include "Elements/PCGCopyPoints.h"
#include "Graph/PCGGPUGraphCompilationContext.h"

#include "ShaderCompilerCore.h"
#include "Containers/StaticArray.h"
#include "Internationalization/Regex.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGCopyPointsKernel)

#define LOCTEXT_NAMESPACE "PCGCopyPointsKernel"

void UPCGCopyPointsKernel::Initialize(const UPCGCopyPointsSettings* InSettings, bool bLogDescriptions)
{
	Super::Initialize(bLogDescriptions);

	Settings = InSettings;
}

const UPCGSettings* UPCGCopyPointsKernel::GetSettings() const
{
	return Settings;
}

bool UPCGCopyPointsKernel::IsKernelValid(FPCGContext* InContext, bool bQuiet) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGCopyPointsKernel::IsKernelValid);

	if (!Super::IsKernelValid(InContext, bQuiet) || !ensure(Settings))
	{
		return false;
	}

	return ValidatePCGNode(InContext, bQuiet, Cast<UPCGSettings>(Settings));
}

bool UPCGCopyPointsKernel::ComputeOutputBindingDataDesc(const UPCGComputeGraph* InGraph, FName InOutputPinLabel, const UPCGDataBinding* InBinding, FPCGDataCollectionDesc& OutDataDesc) const
{
	check(InGraph);
	check(InBinding);

	// Code assumes single output pin.
	if (!ensure(InOutputPinLabel == PCGPinConstants::DefaultOutputLabel))
	{
		return false;
	}

	FPCGDataCollectionDesc SourcePinDesc;
	FPCGDataCollectionDesc TargetPinDesc;
	ensure(InBinding->GetKernelPinDataDesc_GameThread(this, PCGCopyPointsConstants::SourcePointsLabel, /*bIsInput=*/true, SourcePinDesc));
	ensure(InBinding->GetKernelPinDataDesc_GameThread(this, PCGCopyPointsConstants::TargetPointsLabel, /*bIsInput=*/true, TargetPinDesc));

	FPCGDataCollectionDesc PinDesc;

	const int32 NumSources = SourcePinDesc.DataDescs.Num();
	const int32 NumTargets = TargetPinDesc.DataDescs.Num();
	const int32 NumIterations = Settings->bCopyEachSourceOnEveryTarget ? NumSources * NumTargets : FMath::Max(NumSources, NumTargets);

	if (NumSources > 0 && NumTargets > 0 && (Settings->bCopyEachSourceOnEveryTarget || NumSources == NumTargets || NumSources == 1 || NumTargets == 1))
	{
		for (int32 I = 0; I < NumIterations; ++I)
		{
			const int32 SourceIndex = Settings->bCopyEachSourceOnEveryTarget ? (I / NumTargets) : FMath::Min(I, NumSources - 1);
			const int32 TargetIndex = Settings->bCopyEachSourceOnEveryTarget ? (I % NumTargets) : FMath::Min(I, NumTargets - 1);

			const FPCGDataDesc& SourceDesc = SourcePinDesc.DataDescs[SourceIndex];
			const FPCGDataDesc& TargetDesc = TargetPinDesc.DataDescs[TargetIndex];

			FPCGDataDesc& ResultDataDesc = PinDesc.DataDescs.Emplace_GetRef(EPCGDataType::Point, SourceDesc.ElementCount * TargetDesc.ElementCount);

			if (Settings->AttributeInheritance == EPCGCopyPointsMetadataInheritanceMode::SourceFirst)
			{
				ResultDataDesc.AttributeDescs = SourceDesc.AttributeDescs;

				for (const FPCGKernelAttributeDesc& AttrDesc : TargetDesc.AttributeDescs)
				{
					ResultDataDesc.AttributeDescs.AddUnique(AttrDesc);
				}
			}
			else if (Settings->AttributeInheritance == EPCGCopyPointsMetadataInheritanceMode::TargetFirst)
			{
				ResultDataDesc.AttributeDescs = TargetDesc.AttributeDescs;

				for (const FPCGKernelAttributeDesc& AttrDesc : SourceDesc.AttributeDescs)
				{
					ResultDataDesc.AttributeDescs.AddUnique(AttrDesc);
				}
			}
			else if (Settings->AttributeInheritance == EPCGCopyPointsMetadataInheritanceMode::SourceOnly)
			{
				ResultDataDesc.AttributeDescs = SourceDesc.AttributeDescs;
			}
			else if (Settings->AttributeInheritance == EPCGCopyPointsMetadataInheritanceMode::TargetOnly)
			{
				ResultDataDesc.AttributeDescs = TargetDesc.AttributeDescs;
			}

			if (Settings->TagInheritance == EPCGCopyPointsTagInheritanceMode::Source || Settings->TagInheritance == EPCGCopyPointsTagInheritanceMode::Both)
			{
				for (const int32 SourceTagStringKey : SourceDesc.TagStringKeys)
				{
					ResultDataDesc.TagStringKeys.AddUnique(SourceTagStringKey);
				}
			}
			
			if (Settings->TagInheritance == EPCGCopyPointsTagInheritanceMode::Target || Settings->TagInheritance == EPCGCopyPointsTagInheritanceMode::Both)
			{
				for (const int32 TargetTagStringKey : TargetDesc.TagStringKeys)
				{
					ResultDataDesc.TagStringKeys.AddUnique(TargetTagStringKey);
				}
			}
		}
	}

	OutDataDesc = MoveTemp(PinDesc);
	return true;
}

int UPCGCopyPointsKernel::ComputeThreadCount(const UPCGDataBinding* InBinding) const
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
FString UPCGCopyPointsKernel::GetCookedSource(const UPCGComputeGraph* InComputeGraph) const
{
	FString TemplateFile;
	ensure(LoadShaderSourceFile(TEXT("/Plugin/PCG/Private/Elements/PCGCopyPoints.usf"), EShaderPlatform::SP_PCD3D_SM5, &TemplateFile, nullptr));
	return TemplateFile;
}

void UPCGCopyPointsKernel::CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const
{
	Super::CreateAdditionalInputDataInterfaces(InOutContext, InObjectOuter, OutDataInterfaces);

	TObjectPtr<UPCGCopyPointsDataInterface> NodeDI = InOutContext.NewObject_AnyThread<UPCGCopyPointsDataInterface>(InObjectOuter);
	NodeDI->ProducerKernel = this;

	OutDataInterfaces.Add(NodeDI);
}
#endif

void UPCGCopyPointsKernel::GetInputPins(TArray<FPCGPinProperties>& OutPins) const
{
	OutPins.Emplace(PCGCopyPointsConstants::SourcePointsLabel, EPCGDataType::Point);
	OutPins.Emplace(PCGCopyPointsConstants::TargetPointsLabel, EPCGDataType::Point);
}

void UPCGCopyPointsKernel::GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const
{
	OutPins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point);
}

#undef LOCTEXT_NAMESPACE
