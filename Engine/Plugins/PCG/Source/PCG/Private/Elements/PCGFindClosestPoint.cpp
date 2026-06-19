// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGFindClosestPoint.h"

#include "PCGContext.h"
#include "Data/PCGBasePointData.h"
#include "Elements/PCGCopyPoints.h"
#include "Helpers/PCGAsync.h"
#include "Helpers/PCGPointDataHelpers.h"
#include "SpatialAlgo/PCGOctreeQueries.h"
#include "Utils/PCGLogErrors.h"

#include "Algo/AllOf.h"
#include "Algo/Transform.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGFindClosestPoint)

#define LOCTEXT_NAMESPACE "PCGFindClosestPointElement"

namespace PCGFindClosestPoint
{
	static const FName TargetPointIndexAttributeName = "TargetPointIndex";
}

TArray<FPCGPinProperties> UPCGFindClosestPointSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	PinProperties.Emplace_GetRef(PCGCopyPointsConstants::SourcePointsLabel, EPCGDataType::Point).SetRequiredPin();
	PinProperties.Emplace_GetRef(PCGCopyPointsConstants::TargetPointsLabel, EPCGDataType::Point).SetRequiredPin();
	return PinProperties;
}

TArray<FPCGPinProperties> UPCGFindClosestPointSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	PinProperties.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point);
	return PinProperties;
}

FPCGElementPtr UPCGFindClosestPointSettings::CreateElement() const
{
	return MakeShared<FPCGFindClosestPointElement>();
}

EPCGElementExecutionLoopMode FPCGFindClosestPointElement::ExecutionLoopMode(const UPCGSettings* InSettings) const
{
	if (const UPCGFindClosestPointSettings* Settings = Cast<UPCGFindClosestPointSettings>(InSettings))
	{
		return Settings->Operation == EPCGFindClosestPointOperation::EachSourceToEachTarget ? EPCGElementExecutionLoopMode::PrimaryPinAndBroadcastablePins : EPCGElementExecutionLoopMode::SinglePrimaryPin;
	}
	else
	{
		return EPCGElementExecutionLoopMode::NotALoop;
	}
}

bool FPCGFindClosestPointElement::PrepareDataInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGFindClosestPointElement::PrepareData);

	const UPCGFindClosestPointSettings* Settings = InContext->GetInputSettings<UPCGFindClosestPointSettings>();
	check(Settings);

	ContextType* Context = static_cast<ContextType*>(InContext);
	check(Context);

	const TArray<FPCGTaggedData> SourceInputs = Context->InputData.GetInputsByPin(PCGCopyPointsConstants::SourcePointsLabel);
	const TArray<FPCGTaggedData> TargetInputs = Context->InputData.GetInputsByPin(PCGCopyPointsConstants::TargetPointsLabel);

	TArray<const UPCGBasePointData*> SourcePointInputs;
	SourcePointInputs.Reserve(SourceInputs.Num());
	Algo::Transform(SourceInputs, SourcePointInputs, [](const FPCGTaggedData& TaggedData) { return Cast<const UPCGBasePointData>(TaggedData.Data);});

	TArray<const UPCGBasePointData*> TargetPointInputs;
	TargetPointInputs.Reserve(TargetInputs.Num());
	Algo::Transform(TargetInputs, TargetPointInputs, [](const FPCGTaggedData& TaggedData) { return Cast<const UPCGBasePointData>(TaggedData.Data);});

	const int32 NumSource = SourcePointInputs.Num();
	const int32 NumTarget = TargetPointInputs.Num();

	int32 NumIterations = 0;

	EPCGTimeSliceInitResult ExecResult = Context->InitializePerExecutionState([NumSource, NumTarget, InContext, Settings, &NumIterations, &SourcePointInputs, &TargetPointInputs](const ContextType* Context, ExecStateType& OutExecState)
	{
		if (NumSource == 0 || NumTarget == 0 || !Algo::AllOf(SourcePointInputs) || !Algo::AllOf(TargetPointInputs))
		{
			InContext->OutputData = Context->InputData;
			return EPCGTimeSliceInitResult::NoOperation;
		}

		OutExecState.SearchDistance = FMath::Max(Settings->SearchDistance, 0.0);

		switch (Settings->Operation)
		{
		case EPCGFindClosestPointOperation::EachSourceToEachTarget:
		{
			if (NumSource != NumTarget && NumSource != 1 && NumTarget != 1)
			{
				PCGLog::InputOutput::LogInvalidCardinalityError(PCGCopyPointsConstants::SourcePointsLabel, PCGCopyPointsConstants::TargetPointsLabel, Context);
				return EPCGTimeSliceInitResult::AbortExecution;
			}

			NumIterations = FMath::Max(NumSource, NumTarget);
			break;
		}
		case EPCGFindClosestPointOperation::EachSourceToEveryTarget:
			NumIterations = NumSource * NumTarget;
			break;
		}

		// Prime all the octrees
		PCGPointDataHelpers::BulkPrimePointOctrees(TargetPointInputs);

		return EPCGTimeSliceInitResult::Success;
	});

	if (ExecResult != EPCGTimeSliceInitResult::Success)
	{
		return true;
	}

	Context->InitializePerIterationStates(NumIterations, [NumTarget, NumSource, &SourcePointInputs, Settings, InContext, &SourceInputs, &TargetPointInputs](IterStateType& OutIterState, const ExecStateType&, const uint32 IterIndex)
	{
		const int32 SourceIndex = Settings->Operation == EPCGFindClosestPointOperation::EachSourceToEveryTarget ? IterIndex / NumTarget : IterIndex % NumSource;
		const int32 TargetIndex = IterIndex % NumTarget;

		FPCGTaggedData& OutData = InContext->OutputData.TaggedData.Add_GetRef(SourceInputs[SourceIndex]);

		OutIterState.SourceData = SourcePointInputs[SourceIndex];

		if (!OutIterState.SourceData)
		{
			PCGLog::InputOutput::LogTypedDataNotFoundWarning(EPCGDataType::Point, PCGCopyPointsConstants::SourcePointsLabel);
			return EPCGTimeSliceInitResult::NoOperation;
		}

		OutIterState.TargetData = TargetPointInputs[TargetIndex];

		OutIterState.OutputData = CastChecked<UPCGBasePointData>(OutIterState.SourceData->DuplicateData(InContext));
		OutData.Data = OutIterState.OutputData;

		// Also allocate an attribute to write the target point index. Will contain -1 if not found.
		UPCGMetadata* OutputMetadata = OutIterState.OutputData->MutableMetadata();
		OutIterState.TargetPointIndexAttribute = OutputMetadata->CreateAttribute<int32>(PCGFindClosestPoint::TargetPointIndexAttributeName, INDEX_NONE, false, false);

		if (!OutIterState.TargetPointIndexAttribute)
		{
			PCGLog::Metadata::LogFailToCreateAttributeError<int32>(PCGFindClosestPoint::TargetPointIndexAttributeName);
			return EPCGTimeSliceInitResult::NoOperation;
		}

		// Pre-allocate entry keys.
		TArray<PCGMetadataEntryKey> SourceEntryKeys;
		SourceEntryKeys.Reserve(OutIterState.SourceData->GetNumPoints());
		Algo::Transform(OutIterState.SourceData->GetConstMetadataEntryValueRange(), SourceEntryKeys, [](PCGMetadataEntryKey Key) { return Key; });

		TArray<PCGMetadataEntryKey> NewEntries = OutputMetadata->AddEntries(SourceEntryKeys);
		TPCGValueRange<PCGMetadataEntryKey> OutputEntries = OutIterState.OutputData->GetMetadataEntryValueRange();
		for (int32 i = 0; i < NewEntries.Num(); ++i)
		{
			OutputEntries[i] = NewEntries[i];
		}

		if (Settings->bCopyAttributesFromTarget)
		{
			OutputMetadata->AddAttributes(OutIterState.TargetData->ConstMetadata());
		}

		return EPCGTimeSliceInitResult::Success;
	});

	return true;
}

bool FPCGFindClosestPointElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGFindClosestPointElement::Execute);

	ContextType* TimeSlicedContext = static_cast<ContextType*>(InContext);
	check(TimeSlicedContext);

	const UPCGFindClosestPointSettings* Settings = InContext->GetInputSettings<UPCGFindClosestPointSettings>();
	check(Settings);

	if (!TimeSlicedContext->DataIsPreparedForExecution())
	{
		return true;
	}

	return ExecuteSlice(TimeSlicedContext, [InContext, Settings](const ContextType* Context, const ExecStateType& InExecState, IterStateType& OutIterState, const uint32 IterIndex)
	{
		if (Context->GetIterationStateResult(IterIndex) != EPCGTimeSliceInitResult::Success)
		{
			return true;
		}

		// Search will return the closest point. If source data == target data, it will return 2 indices, to be able to filter out itself if needed.
		struct FSearchResult
		{
			TTuple<int32, int32> Indices = {INDEX_NONE, INDEX_NONE};
			TTuple<double, double> MinDistances = {std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
		};

		auto Search = [SearchDistance = InExecState.SearchDistance, &OutIterState](const FVector SourceLocation, const UPCGBasePointData* TargetData) -> FSearchResult
		{
			const bool bKeepTwoDistances = OutIterState.SourceData == TargetData;
			FSearchResult Result;

			UPCGOctreeQueries::ForEachPointInsideSphere(TargetData, SourceLocation, SearchDistance, [bKeepTwoDistances, &Result](const UPCGBasePointData*, int32 Index, double SquaredDistance)
			{
				if (SquaredDistance < Result.MinDistances.Get<0>())
				{
					Result.MinDistances.Get<1>() = Result.MinDistances.Get<0>();
					Result.Indices.Get<1>() = Result.Indices.Get<0>();

					Result.MinDistances.Get<0>() = SquaredDistance;
					Result.Indices.Get<0>() = Index;
				}
				else if (bKeepTwoDistances && SquaredDistance < Result.MinDistances.Get<1>())
				{
					Result.MinDistances.Get<1>() = SquaredDistance;
					Result.Indices.Get<1>() = Index;
				}
			});

			return Result;
		};

		TConstPCGValueRange<FTransform> SourceTransforms = OutIterState.SourceData->GetConstTransformValueRange();
		TPCGValueRange<PCGMetadataEntryKey> OutputEntries = OutIterState.OutputData->GetMetadataEntryValueRange();
		TConstPCGValueRange<PCGMetadataEntryKey> TargetEntries = OutIterState.TargetData->GetConstMetadataEntryValueRange();

		UPCGMetadata* OutputMetadata = OutIterState.OutputData->MutableMetadata();
		const UPCGMetadata* TargetMetadata = OutIterState.TargetData->ConstMetadata();
		
		const bool bSourceIsTarget = OutIterState.TargetData == OutIterState.SourceData;

		auto Init = []() { };

		auto ProcessRange = [&InExecState, &OutIterState, IterIndex, &SourceTransforms, &Search, InContext, &OutputEntries, &TargetEntries, &OutputMetadata, &TargetMetadata, Settings, bSourceIsTarget](int32 StartReadIndex, int32 StartWriteIndex, int32 Count) -> int32
		{
			TArray<int32, TInlineAllocator<64>> TargetIndices;
			TArray<PCGMetadataEntryKey, TInlineAllocator<64>> AllOutputEntriesToCopyTo;
			TArray<PCGMetadataEntryKey, TInlineAllocator<64>> TargetEntriesToCopy;
			TArray<PCGMetadataEntryKey, TInlineAllocator<64>> OutputEntriesToCopyTo;

			TargetIndices.Reserve(Count);
			AllOutputEntriesToCopyTo.Reserve(Count);
			TargetEntriesToCopy.Reserve(Count);
			OutputEntriesToCopyTo.Reserve(Count);

			for (int32 i = 0; i < Count; ++i)
			{
				const int32 ReadIndex = StartReadIndex + i;
				const int32 WriteIndex = StartWriteIndex + i;

				const FVector SourceLocation = SourceTransforms[ReadIndex].GetLocation();

				FSearchResult Result = Search(SourceLocation, OutIterState.TargetData);

				int32 CandidateIndex = Result.Indices.Get<0>();

				if (bSourceIsTarget && CandidateIndex == ReadIndex)
				{
					CandidateIndex = Result.Indices.Get<1>();
				}

				if (!ensure(!bSourceIsTarget || CandidateIndex != ReadIndex))
				{
					CandidateIndex = INDEX_NONE;
				}

				TargetIndices.Add(CandidateIndex);
				AllOutputEntriesToCopyTo.Add(OutputEntries[WriteIndex]);

				// Only copy if we have a target key that is not invalid.
				if (CandidateIndex != INDEX_NONE && Settings->bCopyAttributesFromTarget)
				{
					PCGMetadataEntryKey TargetKey = TargetEntries[CandidateIndex];
					if (TargetKey != PCGInvalidEntryKey)
					{
						TargetEntriesToCopy.Add(TargetKey);
						OutputEntriesToCopyTo.Add(AllOutputEntriesToCopyTo.Last());
					}
				}
			}

			OutIterState.TargetPointIndexAttribute->SetValues<int32>(AllOutputEntriesToCopyTo, TargetIndices);

			if (Settings->bCopyAttributesFromTarget)
			{
				OutputMetadata->SetAttributes(TargetEntriesToCopy, TargetMetadata, OutputEntriesToCopyTo);
			}

			return Count;
		};

		return FPCGAsync::AsyncProcessingOneToOneRangeEx(&InContext->AsyncState, SourceTransforms.Num(), Init, ProcessRange, /*bEnableTimeSlicing=*/true);
	});
}

#undef LOCTEXT_NAMESPACE
