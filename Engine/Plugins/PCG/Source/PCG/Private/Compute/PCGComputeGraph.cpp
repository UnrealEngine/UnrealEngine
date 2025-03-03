// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compute/PCGComputeGraph.h"

#include "PCGGraph.h"
#include "PCGModule.h"
#include "PCGNode.h"
#include "Compute/PCGCompilerDiagnostic.h"
#include "Compute/PCGComputeKernel.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/PCGPinPropertiesGPU.h"
#include "Metadata/PCGMetadata.h"

#include "ComputeFramework/ComputeKernelCompileResult.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGComputeGraph)

#define PCG_DATA_DESCRIPTION_LOGGING 0

uint32 GetTypeHash(const FPCGKernelPin& In)
{
	return HashCombine(GetTypeHash(In.KernelIndex), GetTypeHash(In.PinLabel), GetTypeHash(In.bIsInput));
}

static FPCGCompilerDiagnostic ProcessCompilationMessage(const FComputeKernelCompileMessage& InMessage)
{
	FPCGCompilerDiagnostic Diagnostic;

	if (InMessage.Type == FComputeKernelCompileMessage::EMessageType::Error)
	{
		Diagnostic.Level = EPCGDiagnosticLevel::Error;
	}
	else if (InMessage.Type == FComputeKernelCompileMessage::EMessageType::Warning)
	{
		Diagnostic.Level = EPCGDiagnosticLevel::Warning;
	}
	else if (InMessage.Type == FComputeKernelCompileMessage::EMessageType::Info)
	{
		Diagnostic.Level = EPCGDiagnosticLevel::Info;
	}

	Diagnostic.Line = InMessage.Line;
	Diagnostic.ColumnStart = InMessage.ColumnStart;
	Diagnostic.ColumnEnd = InMessage.ColumnEnd;

	FString Message;
	if (!InMessage.VirtualFilePath.IsEmpty())
	{
		Message = InMessage.VirtualFilePath;
		if (InMessage.Line != -1)
		{
			if (InMessage.ColumnStart == InMessage.ColumnEnd)
			{
				Message += FString::Printf(TEXT(" (%d,%d)"), InMessage.Line, InMessage.ColumnStart);
			}
			else
			{
				Message += FString::Printf(TEXT(" (%d,%d-%d)"), InMessage.Line, InMessage.ColumnStart, InMessage.ColumnEnd);
			}
		}
		Message += TEXT(": ");
	}
	Message += InMessage.Text;
	Diagnostic.Message = FText::FromString(Message);

	return Diagnostic;
}

void UPCGComputeGraph::OnKernelCompilationComplete(int32 InKernelIndex, FComputeKernelCompileResults const& InCompileResults)
{
	const UPCGNode* Node = (KernelToNode.IsValidIndex(InKernelIndex) && KernelToNode[InKernelIndex].IsValid()) ? KernelToNode[InKernelIndex].Get() : nullptr;

	if (Node)
	{
		KernelToCompileMessages.FindOrAdd(KernelToNode[InKernelIndex].Get()) = InCompileResults.Messages;

		UPCGGraph* Graph = Cast<UPCGGraph>(Node->GetOuter());
		if (Graph)
		{
			FPCGCompilerDiagnostics Diagnostics;
			Diagnostics.Diagnostics.Reserve(InCompileResults.Messages.Num());

			Algo::Transform(InCompileResults.Messages, Diagnostics.Diagnostics, [](const FComputeKernelCompileMessage& InMessage)
			{
				return ProcessCompilationMessage(InMessage);
			});

#if WITH_EDITOR
			Graph->OnNodeSourceCompiledDelegate.Broadcast(Node, Diagnostics);
#endif
		}
	}
	else
	{
		// We may in general have kernels with no corresponding node.
		UE_LOG(LogPCG, Verbose, TEXT("Compilation message ignored for kernel index %d which has no associated node."), InKernelIndex);
	}
}

bool UPCGComputeGraph::ComputeKernelBindingDataDesc(int32 InKernelIndex, FName InPinLabel, bool bInIsInputPin, const UPCGDataBinding* InBinding, FPCGDataCollectionDesc& OutDataDesc) const
{
	const int32 BindingIndex = GetBindingIndex(InKernelIndex, InPinLabel, bInIsInputPin);
	if (BindingIndex != INDEX_NONE)
	{
		return ComputeKernelBindingDataDesc(BindingIndex, InBinding, OutDataDesc);
	}
	else
	{
		ensure(false);
		return false;
	}
}

bool UPCGComputeGraph::ComputeKernelBindingDataDesc(int32 InBindingIndex, const UPCGDataBinding* InBinding, FPCGDataCollectionDesc& OutDataDesc) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGComputeGraph::ComputeKernelBindingDataDesc);

	const FComputeGraphEdge& GraphEdge = GraphEdges[InBindingIndex];

#if PCG_DATA_DESCRIPTION_LOGGING
	UE_LOG(LogPCG, Warning, TEXT("Computing data desc for kernel %d, DI '%s', edge index %d (function '%s'), %s"),
		GraphEdge.KernelIndex,
		*DataInterfaces[GraphEdge.DataInterfaceIndex]->GetName(),
		InBindingIndex,
		*GraphEdge.BindingFunctionNameOverride,
		GraphEdge.bKernelInput ? TEXT("INPUT") : TEXT("OUTPUT"));
#endif

	// Find out if this data is coming from CPU (either from CPU nodes or from a separate compute graph).
	if (const FName* VirtualLabel = CPUDataBindingToVirtualPinLabel.Find(InBindingIndex))
	{
		// Create description from compute graph element input data.
		OutDataDesc = FPCGDataCollectionDesc::BuildFromInputDataCollectionAndInputPinLabel(InBinding->InputDataCollection, *VirtualLabel, InBinding);
		return true;
	}
	else if (GraphEdge.bKernelInput)
	{
		if (const int32* UpstreamBindingIndex = DownstreamToUpstreamBinding.Find(InBindingIndex))
		{
			return ComputeKernelBindingDataDesc(*UpstreamBindingIndex, InBinding, OutDataDesc);
		}
		else
		{
			ensure(false);
			return {};
		}
	}
	else
	{
		// Compute description of data from output binding. Data doesn't come from CPU but via a kernel. Consult the kernel for its data description.
		check(KernelInvocations.IsValidIndex(GraphEdge.KernelIndex));
		const UPCGComputeKernel* Kernel = CastChecked<UPCGComputeKernel>(KernelInvocations[GraphEdge.KernelIndex]);

		if (const FName* OutputPinLabel = KernelBindingToPinLabel.Find(InBindingIndex))
		{
			return Kernel->ComputeOutputBindingDataDesc(this, *OutputPinLabel, InBinding, OutDataDesc);
		}
		else
		{
			ensure(false);
			return {};
		}
	}
}

int32 UPCGComputeGraph::GetBindingIndex(int32 InKernelIndex, FName InPinLabel, bool bInIsInput) const
{
	if (const int32* BindingIndex = KernelPinToFirstBinding.Find(FPCGKernelPin(InKernelIndex, InPinLabel, bInIsInput)))
	{
		return *BindingIndex;
	}
	else
	{
		ensure(false);
		return INDEX_NONE;
	}
}

bool UPCGComputeGraph::IsGraphValid(FPCGContext* InContext, bool bQuiet) const
{
	bool bAllKernelsValid = true;

	// Run validation on all kernels.
	for (const UComputeKernel* Kernel : KernelInvocations)
	{
		bAllKernelsValid &= CastChecked<UPCGComputeKernel>(Kernel)->IsKernelValid(InContext, bQuiet);
	}

	return bAllKernelsValid;
}

void UPCGComputeGraph::DebugLogDataDescriptions(const UPCGDataBinding* InBinding) const
{
#if PCG_KERNEL_LOGGING_ENABLED
	const UEnum* PCGDataTypeEnum = StaticEnum<EPCGDataType>();
	const UEnum* PCGKernelAttributeTypeEnum = StaticEnum<EPCGKernelAttributeType>();
	check(PCGDataTypeEnum && PCGKernelAttributeTypeEnum);

	auto LogDataDescription = [this, PCGDataTypeEnum, PCGKernelAttributeTypeEnum](const FPCGDataCollectionDesc& InDataDesc)
	{
		for (int32 DataIndex = 0; DataIndex < InDataDesc.DataDescs.Num(); ++DataIndex)
		{
			const FPCGDataDesc& DataDesc = InDataDesc.DataDescs[DataIndex];

			UE_LOG(LogPCG, Display, TEXT("\t\tData Index %d"), DataIndex);
			UE_LOG(LogPCG, Display, TEXT("\t\t\tType: %s"), *PCGDataTypeEnum->GetDisplayNameTextByValue(static_cast<int64>(DataDesc.Type)).ToString());
			UE_LOG(LogPCG, Display, TEXT("\t\t\tElementCount: %d"), DataDesc.ElementCount);
			UE_LOG(LogPCG, Display, TEXT("\t\t\tAttributes (%d)"), DataDesc.AttributeDescs.Num());

			for (int32 AttributeIndex = 0; AttributeIndex < DataDesc.AttributeDescs.Num(); ++AttributeIndex)
			{
				const FPCGKernelAttributeDesc& AttributeDesc = DataDesc.AttributeDescs[AttributeIndex];

				FString UniqueStringKeys;
				for (int32 StringKey : AttributeDesc.GetUniqueStringKeys())
				{
					UniqueStringKeys += TEXT(", ");
					UniqueStringKeys += FString::Format(TEXT("{0}"), { StringKey });
				}

				UE_LOG(LogPCG, Display, TEXT("\t\t\t\tID: %d\t\tName: %s\t\tType: %s\t\tUniqueStringKeys%s"),
					AttributeDesc.Index,
					*AttributeDesc.Name.ToString(),
					*PCGKernelAttributeTypeEnum->GetDisplayNameTextByValue(static_cast<int64>(AttributeDesc.Type)).ToString(),
					UniqueStringKeys.IsEmpty() ? TEXT(": ") : *UniqueStringKeys);
			}

			UE_LOG(LogPCG, Display, TEXT("\t\t\tTags (%d)"), DataDesc.TagStringKeys.Num());

			FString TagStringKeys;
			for (int32 TagStringKey : DataDesc.TagStringKeys)
			{
				TagStringKeys += TEXT(", ");
				TagStringKeys += FString::Format(TEXT("{0}"), { TagStringKey });
			}

			UE_LOG(LogPCG, Display, TEXT("\t\t\tTag String Keys%s"), *TagStringKeys);
		}
	};

	for (TObjectPtr<const UComputeKernel> Kernel : KernelInvocations)
	{
		if (const UPCGComputeKernel* PCGKernel = Cast<UPCGComputeKernel>(Kernel); PCGKernel && PCGKernel->GetLogDataDescriptions())
		{
			UE_LOG(LogPCG, Display, TEXT("Kernel: %s"), *PCGKernel->GetName());

			TArray<FPCGPinProperties> InputPins;
			PCGKernel->GetInputPins(InputPins);
			for (const FPCGPinProperties& Pin : InputPins)
			{
				if (Pin.Label != NAME_None)
				{
					FPCGDataCollectionDesc DataDesc;
					ensure(InBinding->GetKernelPinDataDesc_GameThread(PCGKernel, Pin.Label, true, DataDesc));
					UE_LOG(LogPCG, Display, TEXT("\tInput Pin: %s (%d data)"), *Pin.Label.ToString(), DataDesc.DataDescs.Num());
					LogDataDescription(DataDesc);
				}
			}

			TArray<FPCGPinPropertiesGPU> OutputPins;
			PCGKernel->GetOutputPins(OutputPins);
			for (const FPCGPinPropertiesGPU& Pin : OutputPins)
			{
				if (Pin.Label != NAME_None)
				{
					FPCGDataCollectionDesc DataDesc;
					ensure(InBinding->GetKernelPinDataDesc_GameThread(PCGKernel, Pin.Label, false, DataDesc));
					UE_LOG(LogPCG, Display, TEXT("\tOutput Pin: %s (%d data)"), *Pin.Label.ToString(), DataDesc.DataDescs.Num());
					LogDataDescription(DataDesc);
				}
			}
		}
	}
#endif
}

#undef PCG_DATA_DESCRIPTION_LOGGING 
