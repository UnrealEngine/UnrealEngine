// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGCopyPointsKernelShared.h"

#include "PCGContext.h"
#include "Compute/PCGComputeKernel.h"
#include "Compute/PCGDataBinding.h"
#include "Compute/Elements/PCGComputeGraphElement.h"
#include "Elements/PCGCopyPoints.h"
#include "Graph/PCGGPUGraphCompilationContext.h"

#define LOCTEXT_NAMESPACE "PCGCopyPointsKernel"

bool PCGCopyPointsKernel::IsKernelDataValid(const UPCGComputeKernel* InKernel, const UPCGCopyPointsSettings* InCopyPointSettings, const FPCGComputeGraphContext* InContext)
{
	check(InCopyPointSettings);
	check(InContext);
	check(InKernel);

	if (const UPCGDataBinding* DataBinding = InContext->DataBinding.Get(); ensure(DataBinding))
	{
		const FPCGDataCollectionDesc* SourcePinDesc = DataBinding->GetCachedKernelPinDataDesc(InKernel, PCGCopyPointsConstants::SourcePointsLabel, /*bIsInputPin=*/true);

		if (!ensure(SourcePinDesc))
		{
			return false;
		}

		const FPCGDataCollectionDesc* TargetPinDesc = DataBinding->GetCachedKernelPinDataDesc(InKernel, PCGCopyPointsConstants::TargetPointsLabel, /*bIsInputPin=*/true);

		if (!ensure(TargetPinDesc))
		{
			return false;
		}

		const int32 NumSources = SourcePinDesc->DataDescs.Num();
		const int32 NumTargets = TargetPinDesc->DataDescs.Num();

		if (!InCopyPointSettings->bCopyEachSourceOnEveryTarget && (NumSources != NumTargets && NumSources != 1 && NumTargets != 1 && NumSources != 0 && NumTargets != 0))
		{
			PCG_KERNEL_VALIDATION_ERR(InContext, InCopyPointSettings, FText::Format(
				LOCTEXT("NumDataMismatch", "Num Sources ({0}), mismatches with Num Targets ({1}). Only supports N:N, 1:N and N:1 operation."),
				NumSources,
				NumTargets));
		}

		if (InCopyPointSettings->bMatchBasedOnAttribute)
		{
			auto ValidateAttributeExists = [InContext, InCopyPointSettings](const FPCGDataCollectionDesc* PinDataDesc) -> bool
			{
				const FName MatchAttributeName = InCopyPointSettings->MatchAttribute;

				// todo_pcg: Can generalize this to any type?
				constexpr EPCGKernelAttributeType MatchAttributeType = EPCGKernelAttributeType::Int;

				for (const FPCGDataDesc& DataDesc : PinDataDesc->DataDescs)
				{
					if (!DataDesc.ContainsAttribute(MatchAttributeName, MatchAttributeType))
					{
						PCG_KERNEL_VALIDATION_ERR(InContext, InCopyPointSettings, FText::Format(
							LOCTEXT("MatchAttributeMissing", "Match attribute '{0}' not found, this attribute must be present on all input data, and be of type Integer."),
							FText::FromName(MatchAttributeName)));

						return false;
					}
				}

				// Valid for execution if we have some data to process.
				return !PinDataDesc->DataDescs.IsEmpty();
			};

			if (!ValidateAttributeExists(SourcePinDesc) || !ValidateAttributeExists(TargetPinDesc))
			{
				return false;
			}
		}
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
