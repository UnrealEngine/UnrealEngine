// Copyright Epic Games, Inc. All Rights Reserved
// .
#include "TedsDragDropOp.h"

namespace UE::Editor::DataStorage::Widgets
{
	void FTedsDragDropOp::Init(FRowHandleArray InDraggedRows)
	{
		DraggedRows = MoveTemp(InDraggedRows);
	}
	
	TSharedRef<FTedsDragDropOp> FTedsDragDropOp::New(FRowHandleArray InDraggedRows)
	{
		TSharedRef<FTedsDragDropOp> Operation = MakeShareable(new FTedsDragDropOp);
		Operation->Init(MoveTemp(InDraggedRows));
		Operation->Construct();
		return Operation;
	}
	
	FRowHandleArrayView FTedsDragDropOp::GetRows() const
	{
		return DraggedRows.GetRows();
	}

	void FTedsDragDropOp::SetDropStatus(EDropTestResult InDropTestResult)
	{
		DropTestResult = InDropTestResult;
	}

	EDropTestResult FTedsDragDropOp::GetDropStatus() const
	{
		return DropTestResult;
	}
}
