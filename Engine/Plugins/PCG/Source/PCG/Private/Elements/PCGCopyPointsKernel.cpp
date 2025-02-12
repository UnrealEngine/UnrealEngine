// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGCopyPointsKernel.h"

#include "PCGContext.h"
#include "PCGModule.h"
#include "PCGParamData.h"
#include "Compute/PCGComputeGraph.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/DataInterfaces/Elements/PCGCopyPointsDataInterface.h"
#include "Compute/Data/PCGProxyForGPUData.h"
#include "Compute/Elements/PCGComputeGraphElement.h"
#include "Elements/PCGCopyPoints.h"
#include "Elements/PCGCopyPointsKernelShared.h"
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

bool UPCGCopyPointsKernel::ComputeOutputBindingDataDesc(const UPCGComputeGraph* InGraph, FName InOutputPinLabel, const UPCGDataBinding* InBinding, FPCGDataCollectionDesc& OutDataDesc) const
{
	check(InGraph);
	check(InBinding);

	// Code assumes single output pin.
	if (!ensure(InOutputPinLabel == PCGPinConstants::DefaultOutputLabel))
	{
		return false;
	}

	// A graph split was injected before this kernel. We expect to find selected flags
	int NumSelected = INDEX_NONE;
	TArray<bool> Selected;
	
	if (Settings->bMatchBasedOnAttribute)
	{
		int32 FirstAnalysisDataIndex = INDEX_NONE;

		if (InBinding->Graph)
		{
			const int32 BindingIndex = InBinding->Graph->GetBindingIndex(KernelIndex, PCGCopyPointsConstants::SelectedFlagsPinLabel, /*bIsInput=*/true);
			if (ensure(BindingIndex != INDEX_NONE))
			{
				if (const FName* VirtualLabel = InGraph->GetVirtualPinLabelFromBindingIndex(BindingIndex))
				{
					FirstAnalysisDataIndex = InBinding->InputDataCollection.TaggedData.IndexOfByPredicate([VirtualLabel](const FPCGTaggedData& InData)
					{
						return InData.Pin == *VirtualLabel;
					});
				}
			}
		}

		if (FirstAnalysisDataIndex != INDEX_NONE)
		{
			const UPCGParamData* AnalysisResultsData = Cast<UPCGParamData>(InBinding->InputDataCollection.TaggedData[FirstAnalysisDataIndex].Data);
			const UPCGMetadata* AnalysisMetadata = AnalysisResultsData ? AnalysisResultsData->ConstMetadata() : nullptr;
			const FPCGMetadataAttributeBase* AnalysisAttributeBase = AnalysisMetadata ? AnalysisMetadata->GetConstAttribute(PCGCopyPointsConstants::SelectedFlagAttributeName) : nullptr;

			if (AnalysisAttributeBase && AnalysisAttributeBase->GetTypeId() == PCG::Private::MetadataTypes<bool>::Id)
			{
				const FPCGMetadataAttribute<bool>* AnalysisAttribute = static_cast<const FPCGMetadataAttribute<bool>*>(AnalysisAttributeBase);
				const int32 NumElements = AnalysisMetadata->GetItemCountForChild();

				Selected.SetNumUninitialized(NumElements);

				NumSelected = 0;

				for (int64 MetadataKey = 0; MetadataKey < NumElements; ++MetadataKey)
				{
					const bool bSelected = AnalysisAttribute->GetValue(MetadataKey);
					Selected[MetadataKey] = bSelected;
					NumSelected += bSelected ? 1 : 0;
				}
			}
			else
			{
				UE_LOG(LogPCG, Warning, TEXT("No analysis data received by copy points kernel, no points will be copied."));
				if (InBinding->InputDataCollection.TaggedData[FirstAnalysisDataIndex].Data->IsA<UPCGProxyForGPUData>())
				{
					UE_LOG(LogPCG, Error, TEXT("Data was not read back."));
				}
				OutDataDesc = {};
				return true;
			}
		}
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
			if (!Selected.IsEmpty() && !Selected[I])
			{
				continue;
			}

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

	// todo_pcg: Figure out how permutations work (GetPermutations/GatherPermutations) so we can unify the two shader files into one.
	if (Settings && Settings->bMatchBasedOnAttribute)
	{
		ensure(LoadShaderSourceFile(TEXT("/Plugin/PCG/Private/Elements/PCGCopyPointsConditional.usf"), EShaderPlatform::SP_PCD3D_SM5, &TemplateFile, nullptr));
	}
	else
	{
		ensure(LoadShaderSourceFile(TEXT("/Plugin/PCG/Private/Elements/PCGCopyPoints.usf"), EShaderPlatform::SP_PCD3D_SM5, &TemplateFile, nullptr));
	}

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

	if (Settings->bMatchBasedOnAttribute)
	{
		// One bool flag per output data that signals if the output data should be computed or not.
		OutPins.Emplace(PCGCopyPointsConstants::SelectedFlagsPinLabel, EPCGDataType::Param);
	}
}

void UPCGCopyPointsKernel::GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const
{
	OutPins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point);
}

#undef LOCTEXT_NAMESPACE
