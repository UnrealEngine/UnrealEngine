// Copyright Epic Games, Inc. All Rights Reserved.

#include "LatticeUndoData.h"

#include "CurveEditor.h"
#include "Tools/Lattice/LatticeDeformer2D.h"

void UCurveEditorTools_LatticeUndoData::SaveState(const FCurveEditor& InEditor, const UE::CurveEditorTools::FLatticeDeformer2D& InDeformer)
{
	ControlPoints = InDeformer.GetControlPoints();

	// The user might change selection - when restoring, we must restore the keys
	CellData.Reset(InDeformer.NumCells());
	for (int32 CellIndex = 0; CellIndex < InDeformer.NumCells(); ++CellIndex)
	{
		CellData.Emplace(
			InDeformer.GetKeyCoordsInCell(CellIndex),
			InDeformer.GetKeyIdsInCell(CellIndex)
			);
	}
	
	Selection = InEditor.Selection;
}

void UCurveEditorTools_LatticeUndoData::RestoreDeformerState(UE::CurveEditorTools::FLatticeDeformer2D& InDeformer) const
{
	// ControlPoints is empty if the user undoes selecting the first selection that created the first deformer.
	if (ControlPoints.IsEmpty()
		// In the future, our tool may be extended to change the number of lattice control points in a UI.
		// Warn implementing developers in case they forget to update this location.
		|| !ensureAlways(ControlPoints.Num() == InDeformer.NumControlPoints()))
	{
		return;
	}
	
	for (int32 PointIndex = 0; PointIndex < ControlPoints.Num(); ++PointIndex)
	{
		TConstArrayView<FVector2D> ControlPoint(&ControlPoints[PointIndex], 1);
		InDeformer.SetControlsPointNoRecompute({ PointIndex }, { ControlPoint });
	}
	
	for (int32 CellIndex = 0; CellIndex < CellData.Num(); ++CellIndex)
	{
		const FCellData& Cell = CellData[CellIndex];
		InDeformer.SetKeyIdsInCell(CellIndex, Cell.KeyIds);
		InDeformer.SetKeyCoordsInCell(CellIndex, Cell.KeyCoords);
	}
}

void UCurveEditorTools_LatticeUndoData::RestoreEditorState(FCurveEditor& InEditor)
{
	InEditor.Selection = Selection;
}

void UCurveEditorTools_LatticeUndoData::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	Selection.SerializeSelection(Ar);
	Ar << CellData;
}

void UCurveEditorTools_LatticeUndoData::PostEditUndo()
{
	UObject::PostEditUndo();
	
	OnPostEditUndo.Broadcast();
}
