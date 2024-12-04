// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CurveEditorSelection.h"
#include "Delegates/Delegate.h"
#include "Serialization/Archive.h"
#include "Tools/Lattice/LatticeDeformer2D.h"
#include "UObject/Object.h"
#include "LatticeUndoData.generated.h"

class FCurveEditor;
namespace UE::CurveEditorTools
{
	class FLatticeDeformer2D;

	enum class ERestoreResult
	{
		Restored,
		DestroyDeformer
	};
}

/** Stores data for the purposes of undo / redo in the lattice tool. */
UCLASS()
class UCurveEditorTools_LatticeUndoData : public UObject
{
	GENERATED_BODY()
public:

	DECLARE_MULTICAST_DELEGATE(FOnPostEditUndo);
	/** Invoked when the user has performed an undo / redo operation. You should call RestoreState. */
	FOnPostEditUndo OnPostEditUndo;

	/** Saves any potential state that needs to be captured for undo and redo. */
	void SaveState(const FCurveEditor& InEditor, const UE::CurveEditorTools::FLatticeDeformer2D& InDeformer);

	
	/** Call in response to OnPostEditUndo. */
	void RestoreDeformerState(UE::CurveEditorTools::FLatticeDeformer2D& InDeformer) const;
	void RestoreEditorState(FCurveEditor& InEditor);

	/** @return The serial number of the selection saved */
	uint32 GetSelectionSerialNumber() const { return Selection.GetSerialNumber(); }

	//~ Begin UObject Interface
	virtual void Serialize(FArchive& Ar) override;
	virtual void PostEditUndo() override;
	//~ End UObject Interface

private:
	
	/** The points the lattice deformer had when the operation was started. */
	UPROPERTY()
	TArray<FVector2D> ControlPoints;

	struct FCellData
	{
		TArray<FVector2D> KeyCoords;
		TArray<UE::CurveEditorTools::FKeyInCurveId> KeyIds;

		FCellData() = default; // Needed by TArray::operator<<
		explicit FCellData(TConstArrayView<FVector2D> KeyCoords, TConstArrayView<UE::CurveEditorTools::FKeyInCurveId> KeyIds)
			: KeyCoords(KeyCoords)
			, KeyIds(KeyIds)
		{}

		friend FArchive& operator<<(FArchive& InArchive, FCellData& InCellData)
		{
			InArchive << InCellData.KeyCoords;
			InArchive << InCellData.KeyIds;
			return InArchive;
		}
	};
	/**
	 * Maps cells to the key data they contained
	 * 
	 * Each index in the outer array corresponds to a cell index.
	 * Each element corresponds to the coordinates of keys in that cell.
	 */
	TArray<FCellData> CellData;

	/**
	 * The lattice operates on the active selection.
	 * 
	 * Suppose the user changes curve A, then curve B, and undoes changing B.
	 * Lattice grid is put back to the keys of curve A... but we must also revert the selection to be what they had when the lattice was over
	 * the keys of curve A (or the selection stays with the keys of curve B).
	 */
	FCurveEditorSelection Selection;
};
