// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/DoodleSlateAreaDrawTool.h"
#include "DoodleScene.h"
#include "Tools/DoodleSlateTool.h"

namespace UE::Doodle
{

FSlateAreaDrawTool::FSlateAreaDrawTool(ESlateAreaDrawToolType InPrimitiveType, FSlateAreaDrawToolOptions InOptions)
	: Type(InPrimitiveType)
	, Options(InOptions)
{
}

void FSlateAreaDrawTool::OnStart(const FSlateToolContext& InContext, const FSlateToolSettings& InSettings)
{
	if (!InContext.Point.IsSet())
	{
		return;
	}

	FBrushStyle BrushStyle = InSettings.BrushStyle;
	BrushStyle.Color.A = Options.StrokeOpacity;

	StartPoint = *InContext.Point;
	Index = INDEX_NONE;

	switch (Type)
	{
	case ESlateAreaDrawToolType::Rectangle:
		Index = InContext.SceneRef.Rectangles.Num();

		InContext.SceneRef.Rectangles.AddRectangle({
			.Point = StartPoint,
			.Size = FVector2f::ZeroVector,
			.FillOpacity = Options.FillOpacity,
			.BrushStyle = BrushStyle,
			.Desc = InSettings.Desc,
		});
		break;

	case ESlateAreaDrawToolType::Ellipse:
		Index = InContext.SceneRef.Ellipses.Num();

		InContext.SceneRef.Ellipses.AddEllipse({
			.Center = StartPoint,
			.Radius = FVector2f::ZeroVector,
			.FillOpacity = Options.FillOpacity,
			.BrushStyle = BrushStyle,
			.Desc = InSettings.Desc,
		});
		break;

	case ESlateAreaDrawToolType::Triangle:
		Index = InContext.SceneRef.Triangles.Num();

		InContext.SceneRef.Triangles.AddTriangle({
			.Points = { StartPoint, StartPoint, StartPoint },
			.FillOpacity = Options.FillOpacity,
			.BrushStyle = BrushStyle,
			.Desc = InSettings.Desc,
		});
		break;

	case ESlateAreaDrawToolType::Line:
		Index = InContext.SceneRef.Lines.Num();

		InContext.SceneRef.Lines.AddLine({
			.Start = StartPoint,
			.End = StartPoint,
			.BrushStyle = BrushStyle,
			.Desc = InSettings.Desc,
		});
		break;

	case ESlateAreaDrawToolType::Arrow:
		Index = InContext.SceneRef.Arrows.Num();

		InContext.SceneRef.Arrows.AddArrow({
			.Start = StartPoint,
			.End = StartPoint,
			.Properties = Options.bBidirectional ? EDoodleArrowProperties::Bidirectional : EDoodleArrowProperties::None,
			.BrushStyle = BrushStyle,
			.Desc = InSettings.Desc,
		});
		break;

	default:
		Index = INDEX_NONE;
		break;
	}

	if (Index != INDEX_NONE)
	{
		InContext.SceneRef.MarkDirty();
	}
}

void FSlateAreaDrawTool::OnUpdate(const FSlateToolContext& InContext)
{
	if (Index == INDEX_NONE || !InContext.Point.IsSet())
	{
		return;
	}

	const FVector2f UpdatePoint = *InContext.Point;

	switch (Type)
	{
	case ESlateAreaDrawToolType::Rectangle:
		if (FMath::IsWithin(Index, 0, InContext.SceneRef.Rectangles.Num()))
		{
			// Start point of the rectangle should change if EndPoint is less than StartPoint
			const FVector2f NewPoint = FVector2f(FMath::Min(StartPoint.X, UpdatePoint.X), FMath::Min(StartPoint.Y, UpdatePoint.Y));
			const FVector2f NewSize  = (UpdatePoint - StartPoint).GetAbs();

			FVector2f& Point = InContext.SceneRef.Rectangles.GetPointsMutable()[Index];
			FVector2f& Size  = InContext.SceneRef.Rectangles.GetSizesMutable()[Index];

			if (!Point.Equals(NewPoint) || !Size.Equals(NewSize))
			{
				Point = NewPoint;
				Size  = NewSize;
				InContext.SceneRef.MarkDirty();
			}
		}
		break;

	case ESlateAreaDrawToolType::Ellipse:
		if (FMath::IsWithin(Index, 0, InContext.SceneRef.Ellipses.Num()))
		{
			// Top left point in the rectangle encompassing the ellipse.
			const FVector2f TopLeft = FVector2f(FMath::Min(StartPoint.X, UpdatePoint.X), FMath::Min(StartPoint.Y, UpdatePoint.Y));
			const FVector2f Size = (UpdatePoint - StartPoint).GetAbs();

			const FVector2f NewRadius = Size * 0.5f;
			const FVector2f NewCenter = TopLeft + NewRadius;

			FVector2f& Center = InContext.SceneRef.Ellipses.GetCentersMutable()[Index];
			FVector2f& Radius = InContext.SceneRef.Ellipses.GetRadiiMutable()[Index];

			if (!Center.Equals(NewCenter) || !Radius.Equals(NewRadius))
			{
				Center = NewCenter;
				Radius = NewRadius;
				InContext.SceneRef.MarkDirty();
			}
		}
		break;

	case ESlateAreaDrawToolType::Triangle:
		if (FMath::IsWithin(Index, 0, InContext.SceneRef.Triangles.Num()))
		{
			// Top left point in the rectangle encompassing the triangle.
			const FVector2f TopLeft  = FVector2f(FMath::Min(StartPoint.X, UpdatePoint.X), FMath::Min(StartPoint.Y, UpdatePoint.Y));
			const FVector2f Size = (UpdatePoint - StartPoint).GetAbs();

			const FVector2f NewPoints[3] = {
				{ TopLeft.X + 0.5f * Size.X, TopLeft.Y },
				{ TopLeft.X, TopLeft.Y + Size.Y },
				{ TopLeft.X + Size.X, TopLeft.Y + Size.Y }
			};
			const TArrayView<FVector2f> Points = InContext.SceneRef.Triangles.GetPointsMutable(Index);

			if (ensure(Points.Num() == 3))
			{
				bool bDirty = false;
				for (int32 PointIndex = 0; PointIndex < 3; ++PointIndex)
				{
					if (!Points[PointIndex].Equals(NewPoints[PointIndex]))
					{
						Points[PointIndex] = NewPoints[PointIndex];
						bDirty = true;
					}
				}
				if (bDirty)
				{
					InContext.SceneRef.MarkDirty();
				}
			}
		}
		break;

	case ESlateAreaDrawToolType::Line:
		if (FMath::IsWithin(Index, 0, InContext.SceneRef.Lines.Num()))
		{
			FVector2f& EndPoint = InContext.SceneRef.Lines.GetPointsMutable(Index)[1];

			if (!EndPoint.Equals(UpdatePoint))
			{
				EndPoint = UpdatePoint;
				InContext.SceneRef.MarkDirty();
			}
		}
		break;

	case ESlateAreaDrawToolType::Arrow:
		if (FMath::IsWithin(Index, 0, InContext.SceneRef.Arrows.Num()))
		{
			FVector2f& EndPoint = InContext.SceneRef.Arrows.GetPointsMutable(Index)[1];

			if (!EndPoint.Equals(UpdatePoint))
			{
				EndPoint = UpdatePoint;
				InContext.SceneRef.MarkDirty();
			}
		}
		break;

	default:
		break;
	}
}

void FSlateAreaDrawTool::OnCommit(const FSlateToolContext& InContext)
{
}

void FSlateAreaDrawTool::OnEnd()
{
	Index = INDEX_NONE;
}

} // UE::Doodle
