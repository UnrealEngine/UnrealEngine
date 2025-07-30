// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/Polygon/PCGOffsetPolygon2D.h"

#include "PCGContext.h"
#include "Data/PCGPolygon2DData.h"

#include "Curve/PolygonOffsetUtils.h"

bool FPCGOffsetPolygonElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGOffsetPolygonElement::Execute);

	const UPCGOffsetPolygon2DSettings* Settings = Context->GetInputSettings<UPCGOffsetPolygon2DSettings>();
	check(Settings);

	TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	TArray<FPCGTaggedData>& Outputs = Context->OutputData.TaggedData;

	for (const FPCGTaggedData& Input : Inputs)
	{
		const UPCGPolygon2DData* PolygonData = Cast<UPCGPolygon2DData>(Input.Data);

		if (!PolygonData)
		{
			PCGLog::InputOutput::LogInvalidInputDataError(Context);
			continue;
		}

		const UE::Geometry::FGeneralPolygon2d& Polygon = PolygonData->GetPolygon();
		TArrayView<const UE::Geometry::FGeneralPolygon2d> PolyView = MakeArrayView(&Polygon, 1);
		TArray<UE::Geometry::FGeneralPolygon2d> OutPolys;

		bool bOperationSuccess = false;

		const double MiterLimit = 2.0;
		const UE::Geometry::EPolygonOffsetJoinType JoinType = UE::Geometry::EPolygonOffsetJoinType::Square;
		const UE::Geometry::EPolygonOffsetEndType EndType = UE::Geometry::EPolygonOffsetEndType::Polygon;

		if (Settings->Operation == EPCGPolygonOffsetOperation::Offset)
		{
			bOperationSuccess = UE::Geometry::PolygonsOffset(
				Settings->Offset,
				PolyView,
				OutPolys,
				/*bCopyOnFailure=*/false,
				MiterLimit,
				JoinType,
				EndType);
		}
		else
		{
			const double FirstOffset = (Settings->Operation == EPCGPolygonOffsetOperation::Open) ? -Settings->Offset : +Settings->Offset;
			const double SecondOffset = -FirstOffset;

			bOperationSuccess = UE::Geometry::PolygonsOffsets(
				FirstOffset,
				SecondOffset,
				PolyView,
				OutPolys,
				/*bCopyOnFailure=*/false,
				MiterLimit,
				JoinType,
				EndType);
		}

		if (bOperationSuccess)
		{
			for (int OutPolyIndex = 0; OutPolyIndex < OutPolys.Num(); ++OutPolyIndex)
			{
				UPCGPolygon2DData* OutPolyData = FPCGContext::NewObject_AnyThread<UPCGPolygon2DData>(Context);

				OutPolyData->InitializeFromData(PolygonData);
				Context->OutputData.TaggedData.Add_GetRef(Input).Data = OutPolyData;
				OutPolyData->SetPolygon(OutPolys[OutPolyIndex]);
				OutPolyData->SetTransform(PolygonData->GetTransform());
			}
		}
		else
		{
			PCGLog::LogWarningOnGraph(NSLOCTEXT("PCGOffsetPolygon2D", "OperationFailed", "Polygon offset operation failed."), Context);
		}
	}

	return true;
}