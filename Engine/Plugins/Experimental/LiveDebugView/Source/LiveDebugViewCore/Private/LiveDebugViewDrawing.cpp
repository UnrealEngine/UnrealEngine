// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LiveDebugViewDrawing.h"

#include "CanvasItem.h"
#include "DebugRenderSceneProxy.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"

namespace UE::LiveDebugView
{

namespace Private
{

constexpr float ScreenMargin = 20.0f;
constexpr float CellPadding = 10.0f;
constexpr EScreenAnchor ErrorOnlyAnchor = EScreenAnchor::TopRight;

float ArrowHeadSize(const FShape& Shape)
{
	return FMath::Clamp(static_cast<float>(FVector::Dist(Shape.A, Shape.B)) * 0.1f, 20.0f, 80.0f);
}

FQuat ShapeRotation(const FShape& Shape)
{
	return FRotator(Shape.B.X, Shape.B.Y, Shape.B.Z).Quaternion();
}

/** One line of text; clipped at the canvas edge rather than wrapped, since layout measures it unwrapped. */
void DrawShadowedText(UCanvas& Canvas, const UFont& Font, const FString& Text, float X, float Y, const FColor& Color)
{
	FFontRenderInfo RenderInfo;
	RenderInfo.bClipText = true;
	Canvas.SetDrawColor(FColor::Black);
	Canvas.DrawText(&Font, Text, X + 1.0f, Y + 1.0f, 1.0f, 1.0f, RenderInfo);
	Canvas.SetDrawColor(Color);
	Canvas.DrawText(&Font, Text, X, Y, 1.0f, 1.0f, RenderInfo);
}

/** Text with line breaks turned into spaces; each table line is drawn one LineHeight tall. */
FString SingleLine(FString Text)
{
	Text.ReplaceCharInline(TEXT('\r'), TEXT(' '));
	Text.ReplaceCharInline(TEXT('\n'), TEXT(' '));
	return Text;
}

/** Clips long values (paths, exported structs) so one column can't fill the screen. */
FString ClipCell(const FString& Text)
{
	return SingleLine(ClipTableText(Text));
}

float TextWidth(UCanvas& Canvas, const UFont& Font, const FString& Text)
{
	float Width = 0.0f;
	float Height = 0.0f;
	Canvas.StrLen(&Font, Text, Width, Height);
	return Width;
}

/** The first error and how many more there are; empty without errors. */
FString ErrorSummary(const FViewResult& Result)
{
	if (Result.Errors.IsEmpty())
	{
		return FString();
	}
	return Result.Errors.Num() > 1 ? FString::Printf(TEXT("%s  (+%d more, see list_views)"), *ClipCell(Result.Errors[0]), Result.Errors.Num() - 1) : ClipCell(Result.Errors[0]);
}

/** Top left of a block stacked at Anchor, kept inside the screen margin horizontally; advances AnchorOffset past it. */
FVector2D PlaceBlock(const UCanvas& Canvas, EScreenAnchor Anchor, float& AnchorOffset, float Width, float Height)
{
	const bool bRight = Anchor == EScreenAnchor::TopRight || Anchor == EScreenAnchor::BottomRight;
	const bool bBottom = Anchor == EScreenAnchor::BottomLeft || Anchor == EScreenAnchor::BottomRight;
	const float Left = bRight ? FMath::Max(ScreenMargin, Canvas.ClipX - Width - ScreenMargin) : ScreenMargin;
	const float Top = bBottom ? Canvas.ClipY - AnchorOffset - Height : AnchorOffset;
	AnchorOffset += Height + CellPadding;
	return FVector2D(Left, Top);
}

void DrawBackground(UCanvas& Canvas, const FVector2D& TopLeft, float Width, float Height)
{
	FCanvasTileItem Background(TopLeft, FVector2D(Width, Height), FLinearColor(0.0f, 0.0f, 0.0f, 0.6f));
	Background.BlendMode = SE_BLEND_Translucent;
	Canvas.DrawItem(Background);
}

void DrawResultOnCanvas(UCanvas& Canvas, const UFont& Font, float LineHeight, TMap<EScreenAnchor, float>& AnchorOffsets, const FViewResult& Result)
{
	for (const FShape& Shape : Result.Shapes)
	{
		if (Shape.Type != EShapeType::Text)
		{
			continue;
		}
		const FVector ScreenLocation = Canvas.Project(Shape.A);
		if (ScreenLocation.Z <= 0.0)
		{
			continue;
		}
		float Width = 0.0f;
		float Height = 0.0f;
		Canvas.StrLen(&Font, Shape.Text, Width, Height);
		DrawShadowedText(Canvas, Font, Shape.Text, ScreenLocation.X - Width * 0.5f, ScreenLocation.Y - Height * 0.5f, Shape.Color);
	}

	const FString ErrorLine = ErrorSummary(Result);
	const bool bShowError = !ErrorLine.IsEmpty();

	if (Result.Tables.IsEmpty() && bShowError)
	{
		const float Width = TextWidth(Canvas, Font, ErrorLine) + CellPadding;
		const float Height = LineHeight + CellPadding;
		const FVector2D TopLeft = PlaceBlock(Canvas, ErrorOnlyAnchor, AnchorOffsets.FindOrAdd(ErrorOnlyAnchor, ScreenMargin), Width, Height);
		DrawBackground(Canvas, TopLeft, Width, Height);
		DrawShadowedText(Canvas, Font, ErrorLine, TopLeft.X + CellPadding * 0.5f, TopLeft.Y + CellPadding * 0.5f, FColor::Red);
		return;
	}

	for (const FTableResult& Table : Result.Tables)
	{
		float& AnchorOffset = AnchorOffsets.FindOrAdd(Table.Anchor, ScreenMargin);

		// Rows past what fits below this anchor's earlier tables are hidden, keeping a line to say so.
		const int32 TotalRows = Table.Cells.Num() + Table.NumOmittedRows;
		const int32 FixedLines = 2 + (bShowError ? 1 : 0);
		const int32 LinesFit = FMath::FloorToInt32((Canvas.ClipY - AnchorOffset - ScreenMargin - CellPadding) / LineHeight);
		if (LinesFit < FixedLines + (TotalRows > 0 ? 1 : 0))
		{
			continue;
		}
		const int32 RowsFit = LinesFit - FixedLines;
		int32 RowsDrawn = FMath::Min3(TotalRows, MaxTableRowsDrawn, RowsFit);
		if (RowsDrawn < TotalRows && RowsDrawn == RowsFit)
		{
			RowsDrawn = FMath::Max(0, RowsDrawn - 1);
		}
		const int32 RowsHidden = TotalRows - RowsDrawn;

		TArray<int32> DrawnRows;
		DrawnRows.Reserve(RowsDrawn);
		for (int32 RowIndex = 0; RowIndex < RowsDrawn; ++RowIndex)
		{
			DrawnRows.Add(RowIndex);
		}
		if (Table.bHasTotalRow && RowsHidden > 0 && !DrawnRows.IsEmpty())
		{
			DrawnRows.Last() = Table.Cells.Num() - 1;
		}

		// Clipped once up front so widths and drawing agree.
		TArray<TArray<FString>> CellTexts;
		CellTexts.SetNum(DrawnRows.Num());
		for (int32 DrawnIndex = 0; DrawnIndex < DrawnRows.Num(); ++DrawnIndex)
		{
			for (const FTableCell& Cell : Table.Cells[DrawnRows[DrawnIndex]])
			{
				CellTexts[DrawnIndex].Add(ClipCell(Cell.Text));
			}
		}

		TArray<float> ColumnWidths;
		for (const FString& Header : Table.Headers)
		{
			ColumnWidths.Add(TextWidth(Canvas, Font, ClipCell(Header)));
		}
		for (const TArray<FString>& Row : CellTexts)
		{
			for (int32 ColumnIndex = 0; ColumnIndex < Row.Num() && ColumnIndex < ColumnWidths.Num(); ++ColumnIndex)
			{
				ColumnWidths[ColumnIndex] = FMath::Max(ColumnWidths[ColumnIndex], TextWidth(Canvas, Font, Row[ColumnIndex]));
			}
		}

		// Columns past the right edge of the screen are hidden, always keeping the first.
		const float MaxTableWidth = Canvas.ClipX - 2.0f * ScreenMargin - CellPadding;
		float TableWidth = 0.0f;
		int32 ColumnsDrawn = 0;
		for (; ColumnsDrawn < ColumnWidths.Num(); ++ColumnsDrawn)
		{
			const float NextWidth = TableWidth + ColumnWidths[ColumnsDrawn] + CellPadding;
			if (ColumnsDrawn > 0 && NextWidth > MaxTableWidth)
			{
				break;
			}
			TableWidth = NextWidth;
		}
		const int32 ColumnsHidden = ColumnWidths.Num() - ColumnsDrawn;
		ColumnWidths.SetNum(ColumnsDrawn);

		const int32 CandidateRows = TotalRows - (Table.bHasTotalRow ? 1 : 0);
		FString Title = FString::Printf(TEXT("%s  (%d/%d)"), *SingleLine(Table.Title), CandidateRows, Result.CandidateCount);
		if (ColumnsHidden > 0)
		{
			Title += FString::Printf(TEXT("  +%d more columns"), ColumnsHidden);
		}
		const FString MoreRowsLine = RowsHidden > 0 ? FString::Printf(TEXT("... +%d more rows"), RowsHidden) : FString();

		TableWidth = FMath::Max(FMath::Max3(TableWidth, TextWidth(Canvas, Font, Title), TextWidth(Canvas, Font, ErrorLine)), TextWidth(Canvas, Font, MoreRowsLine)) + CellPadding;
		const int32 LineCount = FixedLines + RowsDrawn + (RowsHidden > 0 ? 1 : 0);
		const float TableHeight = LineCount * LineHeight + CellPadding;

		const FVector2D TopLeft = PlaceBlock(Canvas, Table.Anchor, AnchorOffset, TableWidth, TableHeight);
		DrawBackground(Canvas, TopLeft, TableWidth, TableHeight);

		const float TextLeft = TopLeft.X + CellPadding * 0.5f;
		float Y = TopLeft.Y + CellPadding * 0.5f;
		DrawShadowedText(Canvas, Font, Title, TextLeft, Y, FColor::Cyan);
		Y += LineHeight;

		if (bShowError)
		{
			DrawShadowedText(Canvas, Font, ErrorLine, TextLeft, Y, FColor::Red);
			Y += LineHeight;
		}

		float X = TextLeft;
		for (int32 ColumnIndex = 0; ColumnIndex < ColumnWidths.Num(); ++ColumnIndex)
		{
			DrawShadowedText(Canvas, Font, ClipCell(Table.Headers[ColumnIndex]), X, Y, FColor::Yellow);
			X += ColumnWidths[ColumnIndex] + CellPadding;
		}
		Y += LineHeight;

		for (int32 DrawnIndex = 0; DrawnIndex < DrawnRows.Num(); ++DrawnIndex)
		{
			X = TextLeft;
			const TArray<FTableCell>& Cells = Table.Cells[DrawnRows[DrawnIndex]];
			for (int32 ColumnIndex = 0; ColumnIndex < Cells.Num() && ColumnIndex < ColumnWidths.Num(); ++ColumnIndex)
			{
				DrawShadowedText(Canvas, Font, CellTexts[DrawnIndex][ColumnIndex], X, Y, Cells[ColumnIndex].Color);
				X += ColumnWidths[ColumnIndex] + CellPadding;
			}
			Y += LineHeight;
		}

		if (RowsHidden > 0)
		{
			DrawShadowedText(Canvas, Font, MoreRowsLine, TextLeft, Y, FColor::Silver);
		}
	}
}

} // namespace Private

void AddShapesToSceneProxy(TConstArrayView<FShape> Shapes, FDebugRenderSceneProxy& SceneProxy)
{
	using EDrawType = FDebugRenderSceneProxy::EDrawType;

	for (const FShape& Shape : Shapes)
	{
		switch (Shape.Type)
		{
		case EShapeType::Line:
			SceneProxy.Lines.Emplace(Shape.A, Shape.B, Shape.Color, Shape.Thickness);
			break;
		case EShapeType::Arrow:
		{
			// The proxy's own arrows ignore thickness, so build the shaft and two fins from lines.
			SceneProxy.Lines.Emplace(Shape.A, Shape.B, Shape.Color, Shape.Thickness);
			FVector Direction = (Shape.B - Shape.A).GetSafeNormal();
			if (Direction.IsZero())
			{
				break;
			}
			FVector Up = FVector::UpVector;
			FVector Right = Direction ^ Up;
			if (!Right.IsNormalized())
			{
				Direction.FindBestAxisVectors(Up, Right);
			}
			const FMatrix Axes(Direction, Right, Up, FVector::ZeroVector);
			const float FinSize = FMath::Sqrt(Private::ArrowHeadSize(Shape));
			SceneProxy.Lines.Emplace(Shape.B, Shape.B + Axes.TransformPosition(FVector(-FinSize, FinSize, 0.0)), Shape.Color, Shape.Thickness);
			SceneProxy.Lines.Emplace(Shape.B, Shape.B + Axes.TransformPosition(FVector(-FinSize, -FinSize, 0.0)), Shape.Color, Shape.Thickness);
			break;
		}
		case EShapeType::Sphere:
			SceneProxy.Spheres.Emplace(Shape.Radius, Shape.A, Shape.Color);
			break;
		case EShapeType::Cone:
		{
			FVector YAxis;
			FVector ZAxis;
			const FVector Direction = Shape.B.GetSafeNormal();
			Direction.FindBestAxisVectors(YAxis, ZAxis);
			const FMatrix ConeToWorld = FScaleMatrix(FVector(Shape.Length)) * FMatrix(Direction, YAxis, ZAxis, Shape.A);
			SceneProxy.Cones.Emplace(ConeToWorld, Shape.HalfAngleDegrees, Shape.HalfAngleDegrees, FLinearColor(Shape.Color), EDrawType::Invalid, Shape.Thickness);
			break;
		}
		case EShapeType::Circle:
			// Circles lie in the XY plane.
			SceneProxy.Circles.Emplace(Shape.A, FVector::UpVector, Shape.Radius, Shape.Color, EDrawType::Invalid, Shape.Thickness);
			break;
		case EShapeType::Capsule:
		{
			// FCapsule starts from the bottom of the capsule; shapes carry its center.
			const FQuat Rotation = Private::ShapeRotation(Shape);
			const FVector ZAxis = Rotation.GetAxisZ();
			SceneProxy.Capsules.Emplace(Shape.A - ZAxis * Shape.Length, Shape.Radius, Rotation.GetAxisX(), Rotation.GetAxisY(), ZAxis, Shape.Length,
				FLinearColor(Shape.Color), EDrawType::Invalid, Shape.Thickness);
			break;
		}
		case EShapeType::Box:
			SceneProxy.Boxes.Emplace(FBox(-Shape.Extent, Shape.Extent), Shape.Color, FTransform(Private::ShapeRotation(Shape), Shape.A), EDrawType::Invalid, Shape.Thickness);
			break;
		case EShapeType::Point:
			// The proxy has no screen-space point, so a point is a sphere whose size is its radius in cm.
			SceneProxy.Spheres.Emplace(Shape.Radius, Shape.A, Shape.Color);
			break;
		default:
			break;
		}
	}
}

void DrawResultsOnCanvas(UCanvas& Canvas, TConstArrayView<const FViewResult*> Results)
{
	const UFont* Font = GEngine != nullptr ? GEngine->GetSmallFont() : nullptr;
	if (Font == nullptr || Results.IsEmpty())
	{
		return;
	}

	float LineHeight = 0.0f;
	{
		float UnusedWidth = 0.0f;
		Canvas.StrLen(Font, TEXT("Ag"), UnusedWidth, LineHeight);
		LineHeight += 2.0f;
	}

	TMap<EScreenAnchor, float> AnchorOffsets;
	for (const FViewResult* Result : Results)
	{
		if (Result != nullptr)
		{
			Private::DrawResultOnCanvas(Canvas, *Font, LineHeight, AnchorOffsets, *Result);
		}
	}
}

} // namespace UE::LiveDebugView
