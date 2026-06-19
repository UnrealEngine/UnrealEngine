// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DragAndDrop/DecoratedDragDropOp.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Input/DragAndDrop.h"

#define UE_API TEDSOPERATIONS_API

namespace UE::Editor::DataStorage::Widgets
{
	// TEDS UI TODO: Instead of using a decorated operation use a default one and allow decorator customization using TEDS UI
	class FTedsDragDropOp : public FDecoratedDragDropOp
	{
	public:
		DRAG_DROP_OPERATOR_TYPE(FTedsDragDropOp, FDecoratedDragDropOp)

		UE_API static TSharedRef<FTedsDragDropOp> New(FRowHandleArray InDraggedRows);

		FRowHandleArrayView    GetRows() const     { return DraggedRows.GetRows(); }
		FRowHandleArray&       GetRowArray()       { return DraggedRows; }
		const FRowHandleArray& GetRowArray() const { return DraggedRows; }

		// Initializes the operation without constructing a cursor decorator window (unlike New()), so it can
		// be added as a sub-op of a composite operation that owns the decorator.
		UE_API void Init(FRowHandleArray InDraggedRows);

	protected:
		FRowHandleArray DraggedRows;
	};
}

#undef UE_API