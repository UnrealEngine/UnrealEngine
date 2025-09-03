// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/Polygon/PCGClipPaths.h"

#include "PCGContext.h"
#include "PCGCustomVersion.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGSplineData.h"
#include "Data/PCGPolygon2DData.h"
#include "Elements/PCGSplitSplines.h"
#include "Elements/Polygon/PCGPolygon2DUtils.h"
#include "Helpers/PCGPolygon2DProcessingHelpers.h"

#include "Curve/PolygonIntersectionUtils.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGClipPaths)

#define LOCTEXT_NAMESPACE "PCGClipPathsElement"

#if WITH_EDITOR
FText UPCGClipPathsSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Clip Paths");
}

FText UPCGClipPathsSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "Clips paths against the polygons, to have the paths either inscribed in the polygons (intersection) or outside the polygons (difference).");
}

void UPCGClipPathsSettings::ApplyDeprecationBeforeUpdatePins(UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins, TArray<TObjectPtr<UPCGPin>>& OutputPins)
{
	Super::ApplyDeprecationBeforeUpdatePins(InOutNode, InputPins, OutputPins);

	if (DataVersion < FPCGCustomVersion::RemovedSpacesInPolygonPinLabels)
	{
		InOutNode->RenameInputPin(PCGPolygon2DUtils::Constants::Deprecated::OldClipPolysLabel, PCGPolygon2DUtils::Constants::ClipPolysLabel);
	}
}
#endif // WITH_EDITOR

FString UPCGClipPathsSettings::GetAdditionalTitleInformation() const
{
	if (const UEnum* EnumPtr = StaticEnum<EPCGClipPathOperation>())
	{
		return EnumPtr->GetDisplayNameTextByValue(static_cast<int64>(Operation)).ToString();
	}
	else
	{
		return FString();
	}
}

TArray<FPCGPinProperties> UPCGClipPathsSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	// @todo_pcg: add landscape spline support?
	PinProperties.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point | EPCGDataType::Spline).SetRequiredPin();
	PinProperties.Emplace(PCGPolygon2DUtils::Constants::ClipPolysLabel, EPCGDataType::Polygon2D);

	return PinProperties;
}

TArray<FPCGPinProperties> UPCGClipPathsSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	// @todo_pcg: add landscape spline support?
	PinProperties.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point | EPCGDataType::Spline);

	return PinProperties;
}

bool FPCGClipPathsElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGCLipPathsElement::Execute);
	const UPCGClipPathsSettings* Settings = Context->GetInputSettings<UPCGClipPathsSettings>();
	check(Settings);

	TArray<FPCGTaggedData> InputPaths = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	TArray<FPCGTaggedData> ClipInputs = Context->InputData.GetInputsByPin(PCGPolygon2DUtils::Constants::ClipPolysLabel);

	// Gather polygons for clipping. Note that we will not gather entry keys here as we will infer metadata only from the input paths.
	bool bHasTransform = false;
	FTransform PolyTransform;
	TArray<UE::Geometry::FGeneralPolygon2d> ClipPolys;
	ClipPolys.Reserve(ClipInputs.Num());

	for (const FPCGTaggedData& ClipInput : ClipInputs)
	{
		if (const UPCGPolygon2DData* ClipPolyData = Cast<UPCGPolygon2DData>(ClipInput.Data))
		{
			PCGPolygon2DProcessingHelpers::AddPolygon(ClipPolyData, ClipPolys, bHasTransform, PolyTransform);
		}
	}

	// Implementation note - there's an assumption that the input points/splines are on the same plane as the polygons.
	// However, that's not guaranteed in anyway, and if we don't have polygons to clip against, then we will return the inputs as is.
	if (!bHasTransform)
	{
		Context->OutputData.TaggedData = InputPaths;
		return true;
	}

	TArray<FVector> Positions;
	TArray<FVector2D> Positions2D;

	for (const FPCGTaggedData& Input : InputPaths)
	{
		// @todo_pcg: we probably want to accept closed splines as paths...
		if (!PCGPolygon2DProcessingHelpers::GetPath(Input.Data, PolyTransform, Settings->SplineMaxDiscretizationError, Positions2D))
		{
			// Unsuppported type
			continue;
		}
		
		TArray<TArrayView<FVector2D>> PathView;
		PathView.Add(MakeArrayView(Positions2D));

		TArray<TArray<FVector2D>> Result;

		bool bOperationSuccessful =
			(Settings->Operation == EPCGClipPathOperation::Intersection && UE::Geometry::PathsIntersection(PathView, ClipPolys, Result)) ||
			(Settings->Operation == EPCGClipPathOperation::Difference && UE::Geometry::PathsDifference(PathView, ClipPolys, Result));

		if (!bOperationSuccessful)
		{
			continue;
		}
		
		TArray<UPCGSpatialData*> PathData;
		PathData.Reserve(Result.Num());

		for (const TArray<FVector2D>& ResultPath : Result)
		{
			if (ResultPath.Num() < 2)
			{
				continue;
			}

			if (const UPCGSplineData* InputSpline = Cast<UPCGSplineData>(Input.Data))
			{
				// Implementation note: while there's a small assumption that the spline is on the polygon plane,
				// in practice as long as it is parallel to the polygons it's fine as the minimum distance will be the right one.
				FVector PathStart = PolyTransform.TransformPosition(FVector(ResultPath[0], 0.0));
				FVector PathEnd = PolyTransform.TransformPosition(FVector(ResultPath.Last(), 0.0));

				double StartKey = InputSpline->SplineStruct.FindInputKeyClosestToWorldLocation(PathStart);
				double EndKey = InputSpline->SplineStruct.FindInputKeyClosestToWorldLocation(PathEnd);

				UPCGSplineData* SplitSplineData = FPCGContext::NewObject_AnyThread<UPCGSplineData>(Context);
				SplitSplineData->InitializeFromData(InputSpline);

				PCGSplitSpline::SplitSpline(InputSpline, SplitSplineData, StartKey, EndKey);

				PathData.Add(SplitSplineData);
			}
			else if (const UPCGBasePointData* InputPointData = Cast<UPCGBasePointData>(Input.Data))
			{
				// Implementation note: stronger assumption that the points are on the plane here.
				// If they aren't, then the sampling method will not work.
				// @todo_pcg : Improve this; we could find key-equivalent and split the points instead.
				TArray<FVector> PathPositions;
				PathPositions.Reserve(ResultPath.Num());

				for (const FVector2D& PathVertex : ResultPath)
				{
					PathPositions.Add(PolyTransform.TransformPosition(FVector(PathVertex, 0.0)));
				}

				UPCGBasePointData* SplitPointPath = FPCGContext::NewPointData_AnyThread(Context);
				FPCGInitializeFromDataParams InitializeDataParams(InputPointData);
				InitializeDataParams.bInheritMetadata = InitializeDataParams.bInheritAttributes = true;
				InitializeDataParams.bInheritSpatialData = false;

				SplitPointPath->InitializeFromDataWithParams(InitializeDataParams);

				SplitPointPath->SetNumPoints(ResultPath.Num());

				const bool bHasMetadata = !!(InputPointData->GetAllocatedProperties() & EPCGPointNativeProperties::MetadataEntry);
				SplitPointPath->AllocateProperties(EPCGPointNativeProperties::Transform | (bHasMetadata ? EPCGPointNativeProperties::MetadataEntry : EPCGPointNativeProperties::None));

				TPCGValueRange<FTransform> PathTransformRange = SplitPointPath->GetTransformValueRange(/*bAllocate=*/false);
				for(int PathVertexIndex = 0; PathVertexIndex < PathPositions.Num(); ++PathVertexIndex)
				{
					PathTransformRange[PathVertexIndex] = FTransform(PathPositions[PathVertexIndex]);
				}

				if (bHasMetadata)
				{
					TPCGValueRange<PCGMetadataEntryKey> SplitPointEntryKeysRange = SplitPointPath->GetMetadataEntryValueRange(/*bAllocate=*/false);
					TArray<PCGMetadataEntryKey> SplitPointEntryKeys = PCGPolygon2DProcessingHelpers::ComputeEntryKeysBySampling(InputPointData, PathPositions, SplitPointPath->MutableMetadata());
					for (int Index = 0; Index < SplitPointEntryKeys.Num(); ++Index)
					{
						SplitPointEntryKeysRange[Index] = SplitPointEntryKeys[Index];
					}
				}

				PathData.Add(SplitPointPath);
			}
			else
			{
				// shouldn't happen
				check(0);
				continue;
			}
		}

		// Create output data for all new path data.
		for (UPCGSpatialData* PathDatum : PathData)
		{
			Context->OutputData.TaggedData.Add_GetRef(Input).Data = PathDatum;
		}
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
