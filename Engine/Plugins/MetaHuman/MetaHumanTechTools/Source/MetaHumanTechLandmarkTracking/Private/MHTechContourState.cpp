// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MHTechContourState.h"

#include "Algo/Find.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MHTechContourState)

void UMHTechContourState::SetContourDataForDrawing(const TMap<FString, TArray<FVector2D>>& InContoursDrawData)
{
	CurveDrawDataFromReducedContours = InContoursDrawData;
}

void UMHTechContourState::SetFullCurveContourDataForDrawing(const TMap<FString, TArray<FVector2D>>& InFullContoursForDraw)
{
	CurveDrawDataFromTrackingContours = InFullContoursForDraw;
}

void UMHTechContourState::ClearGeneratedDrawData()
{
	CurveDrawDataFromReducedContours.Empty();
	CurveDrawDataFromTrackingContours.Empty();
}

bool UMHTechContourState::ControlVertexIsVisible(const FMHTechControlVertex& InVertex) const
{
	bool bVisible = false;

	for (const FString& Curve : InVertex.CurveNames)
	{
		if (const FTrackingContour* Contour = FrameTrackingContourData.TrackingContours.Find(Curve))
		{
			bVisible |= Contour->State.bVisible;
		}
	}

	return bVisible;
}

bool UMHTechContourState::ContourIsVisible(const FString& InCurveName) const
{
	if (const FTrackingContour* Contour = FrameTrackingContourData.TrackingContours.Find(InCurveName))
	{
		return Contour->State.bVisible;
	}

	return false;
}

const TMap<FString, TArray<FVector2D>>& UMHTechContourState::GetReducedDataForDrawing()
{
	return CurveDrawDataFromReducedContours;
}

const TMap<FString, TArray<FVector2D>>& UMHTechContourState::GetTrackingContourDataForDrawing()
{
	return CurveDrawDataFromTrackingContours;
}

FMHTechControlVertex* UMHTechContourState::GetControlVertexFromPointId(const int32 InPointId)
{
	for (TPair<FString, FMHTechReducedContour>& ReducedContour : ReducedContourData)
	{
		FMHTechControlVertex* Contour =
			Algo::FindByPredicate(ReducedContour.Value.ControlVertices, [InPointId](FMHTechControlVertex& InVertex) { return InVertex.PointId == InPointId; });

		if (Contour)
		{
			return Contour;
		}
	}

	return nullptr;
}

TArray<FMHTechControlVertex> UMHTechContourState::GetControlVerticesForCurve(const FString& InCurveName)
{
	TArray<FMHTechControlVertex> ControlVerts;

	if (const FMHTechReducedContour* Contour = ReducedContourData.Find(InCurveName))
	{
		for (const FMHTechControlVertex& Vertex : Contour->ControlVertices)
		{
			ControlVerts.Add(Vertex);
		}
	}

	return ControlVerts;
}

TArray<FVector2D> UMHTechContourState::GetControlVertexPositions(const FString& InCurveName)
{
	TArray<FVector2D> Positions;

	if (const FMHTechReducedContour* Contour = ReducedContourData.Find(InCurveName))
	{
		for (const FMHTechControlVertex& Vertex : Contour->ControlVertices)
		{
			Positions.Add(Vertex.PointPosition);
		}
	}

	return Positions;
}

TArray<int32> UMHTechContourState::GetPointIdsWithEndpointsForCurve(const FString& InCurveName) const
{
	TArray<int32> Ids;
	if (const FMHTechReducedContour* Contour = ReducedContourData.Find(InCurveName))
	{
		for (const FMHTechControlVertex& Vertex : Contour->ControlVertices)
		{
			Ids.Add(Vertex.PointId);
		}

		TPair<FString, FString> EndPoints = GetStartEndNamesForCurve(InCurveName);
		if (!EndPoints.Key.IsEmpty() && !EndPoints.Value.IsEmpty())
		{
			Ids.Append(GetPointIdsForCurve(EndPoints.Key));
			Ids.Append(GetPointIdsForCurve(EndPoints.Value));
		}
	}

	return Ids;
}

TSet<FString> UMHTechContourState::GetSelectedCurves() const
{
	TSet<FString> Curves;
	for (const TPair<FString, FTrackingContour>& Contour : FrameTrackingContourData.TrackingContours)
	{
		if (Contour.Value.State.bSelected)
		{
			Curves.Add(Contour.Key);
		}
	}
	return Curves;
}

TArray<int32> UMHTechContourState::GetPointIdsForCurve(const FString& InCurveName) const
{
	TArray<int32> Ids;

	if (const FMHTechReducedContour* Contour = ReducedContourData.Find(InCurveName))
	{
		for (const FMHTechControlVertex& Vertex : Contour->ControlVertices)
		{
			Ids.Add(Vertex.PointId);
		}
	}

	return Ids;
}

TPair<FString, FString> UMHTechContourState::GetStartEndNamesForCurve(const FString& InCurveName) const
{
	TPair<FString, FString> EndPointNames;

	if (const FTrackingContour* Contour = FrameTrackingContourData.TrackingContours.Find(InCurveName))
	{
		EndPointNames = { Contour->StartPointName, Contour->EndPointName };
	}
	return EndPointNames;
}
