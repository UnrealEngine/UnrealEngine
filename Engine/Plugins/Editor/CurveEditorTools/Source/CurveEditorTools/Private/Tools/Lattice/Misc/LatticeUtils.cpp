// Copyright Epic Games, Inc. All Rights Reserved.

#include "LatticeUtils.h"

#include "CurveEditor.h"
#include "CurveEditorSelection.h"
#include "CurveEditorTypes.h"
#include "Math/NumericLimits.h"
#include "Tools/Lattice/LatticeDeformer2D.h"

#include <type_traits>

namespace UE::CurveEditorTools
{
int32 MatrixIndicesToFlatIndex(int32 InColumn, int32 InRow, int32 InNumColumns)
{
	return InColumn + InRow * InNumColumns;
}

FMatrixIndices FlatIndexToMatrixIndices(int32 InFlatIndex, int32 InNumColumns)
{
	const int32 Col = InFlatIndex % InNumColumns;
	const int32 Row = InFlatIndex / InNumColumns;
	return FMatrixIndices{ Col, Row };
}

FCellCornerIndices GetMatrixCellSlotsWithCorner(int32 InCornerIndex, int32 InNumLatticePointColumns, int32 InNumLatticePointRows)
{
	const auto[Column, Row] = FlatIndexToMatrixIndices(InCornerIndex, InNumLatticePointColumns);

	FCellCornerIndices Result;
	const int32 MaxColumnIndex = InNumLatticePointColumns - 1;
	const int32 MaxRowIndex = InNumLatticePointRows - 1;
	
	const bool bHasTopLeftCell = Column > 0 && Row > 0;
	const bool bHasTopRightCell = Column < MaxColumnIndex && Row > 0;
	const bool bHasBottomRightCell = Column < MaxColumnIndex && Row < MaxRowIndex;
	const bool bHasBottomLeftCell = Column > 0 && Row < MaxRowIndex;

	Result.TopLeft = bHasTopLeftCell			? MatrixIndicesToFlatIndex(Column - 1	, Row - 1		, InNumLatticePointColumns - 1) : INDEX_NONE;
	Result.TopRight = bHasTopRightCell			? MatrixIndicesToFlatIndex(Column		, Row - 1		, InNumLatticePointColumns - 1) : INDEX_NONE;
	Result.BottomLeft = bHasBottomLeftCell		? MatrixIndicesToFlatIndex(Column - 1	, Row			, InNumLatticePointColumns - 1) : INDEX_NONE;
	Result.BottomRight = bHasBottomRightCell	? MatrixIndicesToFlatIndex(Column 		, Row			, InNumLatticePointColumns - 1) : INDEX_NONE;

	return Result;
}

FEdgeVertexIndices GetEdgeIndices(int32 InEdgeIndex, int32 InNumPointsInWidth, int32 InNumPointsInHeight)
{
	const int32 HorizontalEdges = (InNumPointsInWidth - 1) * InNumPointsInHeight;

	// Determine if the edge is horizontal
	if (InEdgeIndex < HorizontalEdges)
	{
		// Horizontal edge
		const int32 Row = InEdgeIndex / (InNumPointsInWidth - 1);            
		const int32 Col = InEdgeIndex % (InNumPointsInWidth - 1);          
		const int32 Left = Row * InNumPointsInWidth + Col;              
		const int32 Right = Row * InNumPointsInWidth + (Col + 1);        
		return { Left, Right };
	}
	else
	{
		// Vertical edge
		const int32 VerticalIndex = InEdgeIndex - HorizontalEdges;
		const int32 Column = VerticalIndex % InNumPointsInWidth;             
		const int32 Row = VerticalIndex / InNumPointsInWidth;             
		const int32 Top = Row * InNumPointsInWidth + Column;              
		const int32 Bottom = (Row + 1) * InNumPointsInWidth + Column;        
		return { Top, Bottom };
	}
}

FCellVertexIndices GetCellIndices(int32 InCellIndex, int32 InNumPointsInWidth)
{
	FCellVertexIndices CellIndices;
	
	const int32 CellWidth = InNumPointsInWidth - 1;
	const auto[CellColumn, CellRow] = FlatIndexToMatrixIndices(InCellIndex, CellWidth);
	
	CellIndices.TopLeft = MatrixIndicesToFlatIndex(CellColumn, CellRow, InNumPointsInWidth);
	CellIndices.TopRight = MatrixIndicesToFlatIndex(CellColumn + 1, CellRow, InNumPointsInWidth);
	CellIndices.BottomRight = MatrixIndicesToFlatIndex(CellColumn + 1, CellRow + 1, InNumPointsInWidth);
	CellIndices.BottomLeft = MatrixIndicesToFlatIndex(CellColumn, CellRow + 1, InNumPointsInWidth);

	return CellIndices;
}

template<typename TCallback> requires std::is_invocable_v<TCallback, const FKeyPosition&>
static void ForEachKey(const FCurveEditor& InCurveEditor, TCallback&& Callback)
{
	const TMap<FCurveModelID, FKeyHandleSet>& Selection = InCurveEditor.Selection.GetAll();
	for (const TPair<FCurveModelID, FKeyHandleSet>& Pair : Selection)
	{
		FCurveModel* CurveModel = InCurveEditor.FindCurve(Pair.Key);
		if (!CurveModel)
		{
			return;
		}

		const TConstArrayView<FKeyHandle> KeyHandles = Pair.Value.AsArray();
		TArray<FKeyPosition> KeyPositions;
		KeyPositions.SetNumUninitialized(KeyHandles.Num());
		CurveModel->GetKeyPositions(KeyHandles, KeyPositions);
		
		for (const FKeyPosition& Position : KeyPositions)
		{
			Callback(Position);
		}
	}
}

TArray<FVector2D> PlaceLatticeGridOverNewKeyPositions(const FLatticeDeformer2D& InDeformer, const FCurveEditor& InCurveEditor)
{
	checkfSlow(!InCurveEditor.Selection.GetAll().IsEmpty(), TEXT("The key selection is supposed to be the same as when the deformer was created!")); 
	FVector2D NewMinValues { TNumericLimits<double>::Max(), TNumericLimits<double>::Max() };;
	ForEachKey(InCurveEditor, [&NewMinValues](const FKeyPosition& Position)
	{
		NewMinValues.X = FMath::Min(Position.InputValue, NewMinValues.X);
		NewMinValues.Y = FMath::Min(Position.OutputValue, NewMinValues.Y);
	});
	
	FVector2D OldMinValues { TNumericLimits<double>::Max(), TNumericLimits<double>::Max() };
	for (const FVector2D& ControlPoint : InDeformer.GetControlPoints())
	{
		OldMinValues.X = FMath::Min(ControlPoint.X, OldMinValues.X);
		OldMinValues.Y = FMath::Min(ControlPoint.Y, OldMinValues.Y);
	}

	// The algorithm assumes that all points have been translated uniformly, like you would if you move the key selection with middle mouse button.
	const FVector2D OldMinToNewMin = NewMinValues - OldMinValues;
	
	TArray<FVector2D> TransformedControlPoints;
	TransformedControlPoints.SetNumUninitialized(InDeformer.NumControlPoints());
	for (int32 ControlPointIndex = 0; ControlPointIndex < InDeformer.NumControlPoints(); ++ControlPointIndex)
	{
		TransformedControlPoints[ControlPointIndex] = InDeformer.GetControlPoints()[ControlPointIndex] + OldMinToNewMin;
	}
	
	return TransformedControlPoints;
}

void AddSelectionToDeformer(FLatticeDeformer2D& InDeformer, const FCurveEditor& InCurveEditor)
{
	for (const TPair<FCurveModelID, FKeyHandleSet>& Pair : InCurveEditor.Selection.GetAll())
	{
		const FCurveModelID CurveId = Pair.Key;
		const FCurveModel* CurveModel = InCurveEditor.FindCurve(CurveId);
		if (!CurveModel)
		{
			continue;
		}

		// Looping like this avoids allocating a big FKeyPosition array.
		TConstArrayView<FKeyHandle> Keys = Pair.Value.AsArray();
		for (int32 Index = 0; Index < Keys.Num(); ++Index)
		{
			const FKeyHandle& KeyId = Keys[Index];
				
			FKeyPosition Position;
			TConstArrayView<FKeyHandle> SingleKeyView(&KeyId, 1);
			TArrayView<FKeyPosition> SinglePositionView(&Position, 1);
			CurveModel->GetKeyPositions(SingleKeyView, SinglePositionView);

			const FVector2D AsVector{ Position.InputValue, Position.OutputValue };
			const TConstArrayView<FVector2D> KeyView(&AsVector, 1);
			InDeformer.AddPoints_BeforeLatticeMoved({ FKeyInCurveId{ KeyId, CurveId } }, KeyView);
		}
	}
}
}
