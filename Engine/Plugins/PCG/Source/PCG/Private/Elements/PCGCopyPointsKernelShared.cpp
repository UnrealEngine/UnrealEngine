// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGCopyPointsKernelShared.h"

#include "PCGContext.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/Elements/PCGComputeGraphElement.h"
#include "Elements/PCGCopyPoints.h"
#include "Graph/PCGGPUGraphCompilationContext.h"

#define LOCTEXT_NAMESPACE "PCGCopyPointsKernel"

bool PCGCopyPointsKernel::IsKernelValid(const UPCGComputeKernel* InKernel, const UPCGCopyPointsSettings* InCopyPointSettings, const FPCGComputeGraphContext* InContext, bool bQuiet)
{
	if (InCopyPointSettings->bMatchBasedOnAttribute)
	{
		if (!InCopyPointSettings->bCopyEachSourceOnEveryTarget)
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, InCopyPointSettings, bQuiet, LOCTEXT("CopyEachSourceOnEveryTargetNotSupported", "Copy Each Source On Every Target must be enabled when Match Based On Attribute is enabled."));
			return false;
		}

		if (const UPCGDataBinding* DataBinding = InContext->DataBinding.Get(); ensure(DataBinding))
		{
			auto ValidateAttributeExists = [InContext, DataBinding, InKernel, InCopyPointSettings, bQuiet](FName InputPin) -> bool
			{
				FPCGDataCollectionDesc PinDataDesc;
				ensure(DataBinding->GetKernelPinDataDesc_GameThread(InKernel, InputPin, /*bIsInputPin=*/true, PinDataDesc));

				const FName MatchAttributeName = InCopyPointSettings->MatchAttribute;

				// todo_pcg: Can generalize this to any type?
				constexpr EPCGKernelAttributeType MatchAttributeType = EPCGKernelAttributeType::Int;

				for (const FPCGDataDesc& DataDesc : PinDataDesc.DataDescs)
				{
					if (!DataDesc.ContainsAttribute(MatchAttributeName, MatchAttributeType))
					{
						PCG_KERNEL_VALIDATION_ERR(InContext, InCopyPointSettings, bQuiet, FText::Format(
							LOCTEXT("MatchAttributeMissing", "Match attribute '{0}' not found, this attribute must be present on all input data, and be of type Integer."),
							FText::FromName(MatchAttributeName)));

						return false;
					}
				}

				// Valid for execution if we have some data to process.
				return !PinDataDesc.DataDescs.IsEmpty();
			};

			if (!ValidateAttributeExists(PCGCopyPointsConstants::SourcePointsLabel) || !ValidateAttributeExists(PCGCopyPointsConstants::TargetPointsLabel))
			{
				return false;
			}
		}
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
