// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/Polygon/PCGCreatePolygon2D.h"

#include "PCGContext.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGSplineData.h"
#include "Data/PCGPolygon2DData.h"
#include "Utils/PCGLogErrors.h"
#include "Helpers/PCGPolygon2DProcessingHelpers.h"

#include "CompGeom/PolygonTriangulation.h"
#include "Curve/PolygonOffsetUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGCreatePolygon2D)

TArray<FPCGPinProperties> UPCGCreatePolygon2DSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> PinProperties;
	// @todo_pcg: add landscape spline support?
	PinProperties.Emplace(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point | EPCGDataType::Spline);

	return PinProperties;
}

bool FPCGCreatePolygonElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGSplitSplineElement::Execute);

	const UPCGCreatePolygon2DSettings* Settings = Context->GetInputSettings<UPCGCreatePolygon2DSettings>();
	check(Settings);

	TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);

	TArray<FVector> Positions;
	TArray<PCGMetadataEntryKey> EntryKeys;

	for (const FPCGTaggedData& Input : Inputs)
	{
		const UPCGSpatialData* SpatialData = nullptr;

		bool bInputIsOpen = false;
		bool bInputFromClosedSpline = false;
		bool bBuildEntryKeysBySampling = false;
		bool bInputHasMetadata = false;

		Positions.Reset();
		EntryKeys.Reset();

		if (const UPCGSplineData* SplineData = Cast<UPCGSplineData>(Input.Data))
		{
			SpatialData = SplineData;
			bInputFromClosedSpline = SplineData->IsClosed();
			bInputIsOpen = !bInputFromClosedSpline;

			// @todo_pcg: this method doesn't allow proper metadata inheritance, we will need to update it.
			const double ErrorTolerance = FMath::Max(Settings->SplineMaxDiscretizationError, 0.001);
			SplineData->SplineStruct.ConvertSplineToPolyLine(ESplineCoordinateSpace::World, ErrorTolerance, Positions);

			if (bInputFromClosedSpline && !Positions.IsEmpty())
			{
				Positions.Pop();
			}

			bInputHasMetadata = !SplineData->GetConstVerticesEntryKeys().IsEmpty();
			bBuildEntryKeysBySampling = bInputHasMetadata;
		}
		else if (const UPCGBasePointData* InputPointData = Cast<UPCGBasePointData>(Input.Data))
		{
			SpatialData = InputPointData;

			const TConstPCGValueRange<FTransform> TransformRange = InputPointData->GetConstTransformValueRange();

			if (TransformRange.Num() > 0)
			{
				Positions.Reserve(TransformRange.Num());
				for (const FTransform& Transform : TransformRange)
				{
					Positions.Emplace(Transform.GetLocation());
				}
			}

			const TConstPCGValueRange<PCGMetadataEntryKey> EntryKeysRange = InputPointData->GetConstMetadataEntryValueRange();

			if (EntryKeysRange.Num() > 0)
			{
				bInputHasMetadata = true;

				// There's no point in getting the entry keys if we're extruding the input path.
				if (Settings->InputType != EPCGCreatePolygonInputType::ForceOpen)
				{
					EntryKeys.Reserve(EntryKeysRange.Num());
					for (const PCGMetadataEntryKey& EK : EntryKeysRange)
					{
						EntryKeys.Add(EK);
					}
				}
			}
		}
		else
		{
			// Unsupported type
			PCGLog::InputOutput::LogInvalidInputDataError(Context);
			continue;
		}

		// @todo_pcg: Eventually, add metadata.
		auto CreatePolygonData = [Context, SpatialData, &Input]()
		{
			UPCGPolygon2DData* Polygon = FPCGContext::NewObject_AnyThread<UPCGPolygon2DData>(Context);
			Polygon->InitializeFromData(SpatialData);
			Context->OutputData.TaggedData.Add_GetRef(Input).Data = Polygon;
			return Polygon;
		};

		// Project the positions so they lie on a plane. Note that we'll assume at this point that the polygon is always closed, regardless of whether that's true or not, without loss of generality.
		FVector PlaneNormal = FVector::UpVector;
		FVector PlaneCentroid = FVector::ZeroVector;
		PolygonTriangulation::ComputePolygonPlane(Positions, PlaneNormal, PlaneCentroid);

		// If the polygon is a point/line or otherwise has a null area, assume normal
		if (PlaneNormal.SquaredLength() < UE_KINDA_SMALL_NUMBER)
		{
			PlaneNormal = FVector::UpVector;
		}

		FTransform PlaneTransform;
		PlaneTransform.SetRotation(FRotationMatrix::MakeFromZ(PlaneNormal).ToQuat());
		PlaneTransform.SetLocation(PlaneCentroid);

		TArray<FVector2D> Positions2D;
		Positions2D.Reserve(Positions.Num());
		for (const FVector& Position : Positions)
		{
			FVector LocalPosition = PlaneTransform.InverseTransformPosition(Position);
			Positions2D.Emplace(LocalPosition.X, LocalPosition.Y);
		}

		const bool bCreateOpenPolygon = (Settings->InputType == EPCGCreatePolygonInputType::ForceOpen || (bInputIsOpen && Settings->InputType == EPCGCreatePolygonInputType::Automatic));

		if (bCreateOpenPolygon)
		{
			// Special case: if we had a closed polygon but forced this here to be considered as an opened polygon, we'll still respect the loop.
			if (bInputFromClosedSpline && !Positions2D.IsEmpty())
			{
				const FVector2D FirstPosition2D = Positions2D[0];
				Positions2D.Add(FirstPosition2D);
			}

			//Note: same values as FGeometryScriptOpenPathOffsetOptions, but could be parametrized in advanced settings
			UE::Geometry::FOffsetPolygon2d PolygonOffset;
			PolygonOffset.EndType = UE::Geometry::EPolygonOffsetEndType::Square;
			PolygonOffset.JoinType = UE::Geometry::EPolygonOffsetJoinType::Square;
			PolygonOffset.MiterLimit = 2.0;
			PolygonOffset.MaxStepsPerRadian = 10.0;
			PolygonOffset.DefaultStepsPerRadianScale = 1.0;
			PolygonOffset.Offset = Settings->OpenPolygonWidth;
			PolygonOffset.Polygons.Add(MoveTemp(Positions2D));

			bool bOperationSuccessful = PolygonOffset.ComputeResult();
			if (bOperationSuccessful)
			{
				for (int PolyIndex = 0; PolyIndex < PolygonOffset.Result.Num(); ++PolyIndex)
				{
					UE::Geometry::FGeneralPolygon2d& Poly = PolygonOffset.Result[PolyIndex];

					if (Poly.OuterIsClockwise())
					{
						Poly.Reverse();
					}

					UPCGPolygon2DData* Polygon = CreatePolygonData();

					if (bInputHasMetadata)
					{
						EntryKeys = PCGPolygon2DProcessingHelpers::ComputeEntryKeysByNearestSegmentSampling(SpatialData, Settings->OpenPolygonWidth, Poly, PlaneTransform, Polygon->MutableMetadata());
					}

					TConstArrayView<PCGMetadataEntryKey> EntryKeysView(EntryKeys);

					Polygon->SetPolygon(MoveTemp(Poly), EntryKeysView.IsEmpty() ? nullptr : &EntryKeysView);
					Polygon->SetTransform(PlaneTransform);
				}
			}
			else
			{
				// The offset failed, not something we can do a lot about at this point.
				PCGLog::LogWarningOnGraph(NSLOCTEXT("PCGCreatePolygon2DElement", "ErrorInPolygonOffset", "Unable to create extruded polygon from open polygon."), Context);
				continue;
			}
		}
		else
		{
			// Create the outer polygon
			UE::Geometry::FPolygon2d OuterPolygon(Positions2D);
			UE::Geometry::FGeneralPolygon2d NewPolygon(OuterPolygon);

			if (NewPolygon.OuterIsClockwise())
			{
				NewPolygon.Reverse();
			}

			UPCGPolygon2DData* Polygon = CreatePolygonData();

			// Once we've created the polygon object we can assign new metadata entries as needed.
			if (bBuildEntryKeysBySampling)
			{
				EntryKeys = PCGPolygon2DProcessingHelpers::ComputeEntryKeysBySampling(SpatialData, Positions, Polygon->MutableMetadata());
			}

			TConstArrayView<PCGMetadataEntryKey> EntryKeysView(EntryKeys);
			Polygon->SetPolygon(MoveTemp(NewPolygon), EntryKeysView.IsEmpty() ? nullptr : &EntryKeysView);
			Polygon->SetTransform(PlaneTransform);

			// @todo_pcg: Create hole polygons / multi polygons...
		}
	}

	return true;
}
