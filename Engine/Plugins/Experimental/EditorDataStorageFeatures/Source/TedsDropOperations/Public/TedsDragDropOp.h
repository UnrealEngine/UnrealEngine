// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DragAndDrop/DecoratedDragDropOp.h"
#include "Elements/Framework/TypedElementDataStorageWidget.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Input/DragAndDrop.h"

#define UE_API TEDSDROPOPERATIONS_API

namespace UE::Editor::DataStorage::Widgets
{
	enum EDropTestResult
	{
		NoTestsRun, // Default = no drop tests have been run yet
		SomeRowsPass, // Some but not all  the rows passed the drop test
		AllRowsPass // All the rows passed the drop test
	};
	
	// TEDS UI TODO: Instead of using a decorated operation use a default one and allow decorator customization using TEDS UI
	class FTedsDragDropOp : public FDecoratedDragDropOp
	{
	public:
		DRAG_DROP_OPERATOR_TYPE(FTedsDragDropOperation, FDecoratedDragDropOp)

		UE_API virtual ~FTedsDragDropOp() override = default;
		UE_API static TSharedRef<FTedsDragDropOp> New(FRowHandleArray InDraggedRows);
		UE_API FRowHandleArrayView GetRows() const;
		UE_API void SetDropStatus(EDropTestResult InDropStatus);
		UE_API EDropTestResult GetDropStatus() const;
		
	protected:
		void Init(FRowHandleArray InDraggedRows);
		
	protected:
		FRowHandleArray DraggedRows;
		EDropTestResult DropTestResult = EDropTestResult::NoTestsRun;
	};
}

#undef UE_API