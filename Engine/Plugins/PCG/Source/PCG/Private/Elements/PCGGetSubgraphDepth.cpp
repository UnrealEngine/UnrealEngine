// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGGetSubgraphDepth.h"

#include "PCGGraph.h"
#include "PCGParamData.h"
#include "PCGPin.h"
#include "Graph/PCGStackContext.h"
#include "Metadata/PCGMetadata.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGGetSubgraphDepth)

#define LOCTEXT_NAMESPACE "PCGGetSubgraphDepthElement"

namespace PCGGetSubgraphDepthConstants
{
	static const FName DepthAttributeName = TEXT("Depth");
}

#if WITH_EDITOR
FText UPCGGetSubgraphDepthSettings::GetNodeTooltipText() const
{
	return LOCTEXT("GetSubgraphDepthTooltip", "Returns the call depth of this graph.");
}

EPCGChangeType UPCGGetSubgraphDepthSettings::GetChangeTypeForProperty(const FName& InPropertyName) const
{
	return Super::GetChangeTypeForProperty(InPropertyName) | EPCGChangeType::Cosmetic;
}
#endif // WITH_EDITOR

TArray<FPCGPinProperties> UPCGGetSubgraphDepthSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	PinProperties.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Param);

	return PinProperties;
}

FString UPCGGetSubgraphDepthSettings::GetAdditionalTitleInformation() const
{
	if (const UEnum* EnumPtr = StaticEnum<EPCGSubgraphDepthMode>())
	{
		return FText::Format(LOCTEXT("AdditionalTitle", "Get {0}"), EnumPtr->GetDisplayNameTextByValue(static_cast<int64>(Mode))).ToString();
	}
	else
	{
		return FString();
	}
}

FPCGElementPtr UPCGGetSubgraphDepthSettings::CreateElement() const
{
	return MakeShared<FPCGGetSubgraphDepthElement>();
}

bool FPCGGetSubgraphDepthElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGGetSubgraphDepthElement::Execute);

	check(Context);

	const UPCGGetSubgraphDepthSettings* Settings = Context->GetInputSettings<UPCGGetSubgraphDepthSettings>();
	check(Settings);

	bool bRecursive = Settings->Mode == EPCGSubgraphDepthMode::RecursiveDepth;
	const UPCGGraph* ThisGraph = nullptr;

	if (bRecursive)
	{
		ThisGraph = Context->Node ? Context->Node->GetGraph() : nullptr;

		if (!ThisGraph)
		{
			PCGE_LOG(Error, GraphAndLog, LOCTEXT("NodeIsNotInAGraph", "Unable to retrieve originating graph, so impossible to find recursive depth."));
			return true;
		}
	}

	if (!ensure(Context->Stack))
	{
		PCGE_LOG(Error, LogOnly, LOCTEXT("ContextHasNoExecutionStack", "The execution context is malformed and has no call stack."));
		return true;
	}

	const FPCGStack* Stack = Context->Stack;
	const TArray<FPCGStackFrame>& StackFrames = Stack->GetStackFrames();
	int Depth = 0;

	for (const FPCGStackFrame& StackFrame : StackFrames)
	{
		if (const UPCGGraph* Graph = Cast<UPCGGraph>(StackFrame.Object.Get()))
		{
			if (!bRecursive || Graph == ThisGraph)
			{
				++Depth;
			}
		}
	}

	// Finally, since we count everything, including the root and self, we need to remove one.
	Depth = FMath::Max(0, Depth - 1);

	UPCGParamData* DepthParamData = FPCGContext::NewObject_AnyThread<UPCGParamData>(Context);
	check(DepthParamData && DepthParamData->Metadata);

	FPCGTaggedData& OutputData = Context->OutputData.TaggedData.Emplace_GetRef();
	OutputData.Data = DepthParamData;

	FPCGMetadataAttribute<int>* DepthAttribute = DepthParamData->Metadata->CreateAttribute<int>(PCGGetSubgraphDepthConstants::DepthAttributeName, Depth, /*bAllowInterpolation=*/false, /*bOverrideParent=*/false);
	check(DepthAttribute);

	DepthParamData->Metadata->AddEntry();

	return true;
}

#undef LOCTEXT_NAMESPACE