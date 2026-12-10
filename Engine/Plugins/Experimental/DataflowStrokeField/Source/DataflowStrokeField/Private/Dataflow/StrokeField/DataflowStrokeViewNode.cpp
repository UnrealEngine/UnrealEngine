// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/StrokeField/DataflowStrokeViewNode.h"

#include "Dataflow/DataflowNodeColorsRegistry.h"
#include "Dataflow/DataflowNodeFactory.h"
#include "Dataflow/DataflowMesh.h"
#include "Dataflow/StrokeField/DataflowStrokeFieldSamplerNode.h"
#include "GeometryCollection/ManagedArrayCollection.h"

namespace UE::Dataflow
{
	void RegisterStrokeFieldNodes()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowStrokeViewNode);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowStrokeFieldSamplerNode);

		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_SETTINGS_BY_TYPE("FDataflowStrokeViews", FLinearColor(1.f, 0.6f, 0.2f), 2.f);
	}
}

FDataflowStrokeViewNode::FDataflowStrokeViewNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowToolNode(InParam, InGuid)
{
	RegisterInputConnection(&Views);
	RegisterInputConnection(&Surface);

	RegisterOutputConnection(&Views, &Views);
	RegisterOutputConnection(&Surface, &Surface);
}

namespace UE::Dataflow::StrokeField::Private
{
	const FName StrokesGroup("Strokes");
	const FName PointsAttribute("Points");
	const FName WeightsAttribute("Weights");
	const FName ClosedAttribute("Closed");
	const FName BrushSizeAttribute("BrushSize");
	const FName ColorAttribute("Color");

	const FName CameraGroup("Camera");
	const FName OriginAttribute("Origin");
	const FName DirectionAttribute("Direction");
	const FName FieldOfViewAttribute("FieldOfView");

	/**
	* The frozen world to clip transform, one matrix entry per element, row major.
	*
	* A managed array collection has no matrix type, and the float vector types would cost the
	* translation terms the precision they need away from the world origin.
	*/
	const FName ProjectionGroup("Projection");
	const FName ElementAttribute("Element");
	constexpr int32 NumProjectionElements = 16;

	void SaveViewToSnapshot(const FDataflowStrokeView& InView, FDataflowToolNodeSnapshot& OutSnapshot)
	{
		FManagedArrayCollection& Data = OutSnapshot.Data;
		Data.Reset();

		const int32 NumStrokes = InView.Strokes.Num();

		Data.AddGroup(StrokesGroup);
		Data.AddElements(NumStrokes, StrokesGroup);

		TManagedArray<TArray<FVector2f>>& Points = Data.AddAttribute<TArray<FVector2f>>(PointsAttribute, StrokesGroup);
		TManagedArray<TArray<float>>& Weights = Data.AddAttribute<TArray<float>>(WeightsAttribute, StrokesGroup);
		TManagedArray<bool>& Closed = Data.AddAttribute<bool>(ClosedAttribute, StrokesGroup);
		TManagedArray<float>& BrushSize = Data.AddAttribute<float>(BrushSizeAttribute, StrokesGroup);
		TManagedArray<FLinearColor>& Color = Data.AddAttribute<FLinearColor>(ColorAttribute, StrokesGroup);

		int32 NumPoints = 0;
		for (int32 StrokeIndex = 0; StrokeIndex < NumStrokes; ++StrokeIndex)
		{
			const FDataflowStroke& Stroke = InView.Strokes[StrokeIndex];

			TArray<FVector2f>& StrokePoints = Points[StrokeIndex];
			TArray<float>& StrokeWeights = Weights[StrokeIndex];
			StrokePoints.Reserve(Stroke.Points.Num());
			StrokeWeights.Reserve(Stroke.Points.Num());

			for (const FDataflowStrokePoint& Point : Stroke.Points)
			{
				StrokePoints.Add(Point.Position);
				StrokeWeights.Add(Point.Weight);
			}

			Closed[StrokeIndex] = Stroke.bClosed;
			BrushSize[StrokeIndex] = Stroke.BrushSize;
			Color[StrokeIndex] = Stroke.Color;

			NumPoints += Stroke.Points.Num();
		}

		Data.AddGroup(CameraGroup);
		Data.AddElements(1, CameraGroup);
		Data.AddAttribute<FVector3d>(OriginAttribute, CameraGroup)[0] = InView.ViewOrigin;
		Data.AddAttribute<FVector3d>(DirectionAttribute, CameraGroup)[0] = InView.ViewDirection;
		Data.AddAttribute<float>(FieldOfViewAttribute, CameraGroup)[0] = InView.ViewFOVDegrees;

		Data.AddGroup(ProjectionGroup);
		Data.AddElements(NumProjectionElements, ProjectionGroup);
		TManagedArray<double>& Projection = Data.AddAttribute<double>(ElementAttribute, ProjectionGroup);
		for (int32 Row = 0; Row < 4; ++Row)
		{
			for (int32 Column = 0; Column < 4; ++Column)
			{
				Projection[Row * 4 + Column] = InView.ViewProjection.M[Row][Column];
			}
		}

		OutSnapshot.Name = TEXT("Stroke View");
		OutSnapshot.Description = FString::Format(TEXT("{0} strokes, {1} points"),
			{ FString::FormatAsNumber(NumStrokes), FString::FormatAsNumber(NumPoints) });
	}

	void LoadViewFromSnapshot(const FDataflowToolNodeSnapshot& InSnapshot, FDataflowStrokeView& OutView)
	{
		const FManagedArrayCollection& Data = InSnapshot.Data;

		OutView.Strokes.Reset();

		const TManagedArray<TArray<FVector2f>>* const Points = Data.FindAttribute<TArray<FVector2f>>(PointsAttribute, StrokesGroup);
		const TManagedArray<TArray<float>>* const Weights = Data.FindAttribute<TArray<float>>(WeightsAttribute, StrokesGroup);
		const TManagedArray<bool>* const Closed = Data.FindAttribute<bool>(ClosedAttribute, StrokesGroup);
		const TManagedArray<float>* const BrushSize = Data.FindAttribute<float>(BrushSizeAttribute, StrokesGroup);
		const TManagedArray<FLinearColor>* const Color = Data.FindAttribute<FLinearColor>(ColorAttribute, StrokesGroup);

		if (Points && Weights && Closed && BrushSize && Color)
		{
			const int32 NumStrokes = Data.NumElements(StrokesGroup);
			OutView.Strokes.Reserve(NumStrokes);

			for (int32 StrokeIndex = 0; StrokeIndex < NumStrokes; ++StrokeIndex)
			{
				const TArray<FVector2f>& StrokePoints = (*Points)[StrokeIndex];
				const TArray<float>& StrokeWeights = (*Weights)[StrokeIndex];

				FDataflowStroke& Stroke = OutView.Strokes.AddDefaulted_GetRef();
				Stroke.bClosed = (*Closed)[StrokeIndex];
				Stroke.BrushSize = (*BrushSize)[StrokeIndex];
				Stroke.Color = (*Color)[StrokeIndex];

				Stroke.Points.Reserve(StrokePoints.Num());
				for (int32 PointIndex = 0; PointIndex < StrokePoints.Num(); ++PointIndex)
				{
					FDataflowStrokePoint& Point = Stroke.Points.AddDefaulted_GetRef();
					Point.Position = StrokePoints[PointIndex];
					Point.Weight = StrokeWeights.IsValidIndex(PointIndex) ? StrokeWeights[PointIndex] : 1.0f;
				}
			}
		}

		if (const TManagedArray<FVector3d>* const Origin = Data.FindAttribute<FVector3d>(OriginAttribute, CameraGroup))
		{
			OutView.ViewOrigin = (*Origin)[0];
		}
		if (const TManagedArray<FVector3d>* const Direction = Data.FindAttribute<FVector3d>(DirectionAttribute, CameraGroup))
		{
			OutView.ViewDirection = (*Direction)[0];
		}
		if (const TManagedArray<float>* const FieldOfView = Data.FindAttribute<float>(FieldOfViewAttribute, CameraGroup))
		{
			OutView.ViewFOVDegrees = (*FieldOfView)[0];
		}

		const TManagedArray<double>* const Projection = Data.FindAttribute<double>(ElementAttribute, ProjectionGroup);
		if (Projection && Data.NumElements(ProjectionGroup) == NumProjectionElements)
		{
			for (int32 Row = 0; Row < 4; ++Row)
			{
				for (int32 Column = 0; Column < 4; ++Column)
				{
					OutView.ViewProjection.M[Row][Column] = (*Projection)[Row * 4 + Column];
				}
			}
		}
	}
}

void FDataflowStrokeViewNode::SaveView(UE::Dataflow::FContext& Context, const FDataflowStrokeView& InView)
{
	FDataflowStrokeView ViewToSave = InView;
	ViewToSave.Sanitize();

	FDataflowToolNodeSnapshot& Snapshot = AddSnapshot(Context);
	UE::Dataflow::StrokeField::Private::SaveViewToSnapshot(ViewToSave, Snapshot);

	// Adding the snapshot invalidates while it is still empty, so the drawing needs one of its own.
	Invalidate();
}

bool FDataflowStrokeViewNode::LoadView(const UE::Dataflow::FContext& Context, FDataflowStrokeView& OutView) const
{
	const FDataflowToolNodeSnapshot* const Snapshot = GetActiveSnapshot(Context);
	if (!Snapshot)
	{
		return false;
	}

	UE::Dataflow::StrokeField::Private::LoadViewFromSnapshot(*Snapshot, OutView);
	OutView.Settings = Settings;

	return true;
}

void FDataflowStrokeViewNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Views))
	{
		FDataflowStrokeViews OutViews = GetValue(Context, &Views);

		FDataflowStrokeView OwnView;
		if (LoadView(Context, OwnView) && !OwnView.Strokes.IsEmpty())
		{
			OutViews.Views.Add(MoveTemp(OwnView));
		}

		SetValue(Context, MoveTemp(OutViews), &Views);
	}
	else if (Out->IsA(&Surface))
	{
		SafeForwardInput(Context, &Surface, &Surface);
	}
}
