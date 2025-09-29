// Copyright Epic Games, Inc. All Rights Reserved.

#include "OutlinerDragDropOps.h"
#include "Common/GraphEditorSchemaActions.h"
#include "Variables/Outliner/VariablesOutlinerCategoryItem.h"

#define LOCTEXT_NAMESPACE "OutlinerDragDropOps"

namespace UE::UAF::Editor
{

TSharedPtr<FVariableDragDropOp> FVariableDragDropOp::New(TSharedPtr<FAnimNextSchemaAction_Variable> InAction, TSharedPtr<FVariablesOutlinerEntryItem> InEntry)
{
	TSharedPtr<FVariableDragDropOp> NewOp = MakeShared<FVariableDragDropOp>();
	NewOp->WeakItem = InEntry;
	NewOp->SourceAction = InAction;
	NewOp->Construct();
	return NewOp;
}

TSharedPtr<FAnimNextSchemaAction_Variable> FVariableDragDropOp::GetAction() const
{
	if (SourceAction.IsValid())
	{
		return StaticCastSharedPtr<FAnimNextSchemaAction_Variable>(SourceAction);
	}

	return nullptr;
}

TSharedPtr<FFunctionDragDropOp> FFunctionDragDropOp::New(TSharedPtr<FAnimNextSchemaAction_Function> InAction, TSharedPtr<FFunctionsOutlinerEntryItem> InEntry)
{
	TSharedPtr<FFunctionDragDropOp> NewOp = MakeShared<FFunctionDragDropOp>();
	NewOp->WeakItem = InEntry;
	NewOp->SourceAction = InAction;
	NewOp->Construct();
	return NewOp;
}

void FFunctionDragDropOp::GetDefaultStatusSymbol(const FSlateBrush*& PrimaryBrushOut, FSlateColor& IconColorOut, FSlateBrush const*& SecondaryBrushOut, FSlateColor& SecondaryColorOut) const
{	
	if (SourceAction.IsValid())
	{
		PrimaryBrushOut = StaticCastSharedPtr<FAnimNextSchemaAction_Function>(SourceAction)->GetIconBrush();
		IconColorOut = StaticCastSharedPtr<FAnimNextSchemaAction_Function>(SourceAction)->GetIconColor();
	}
	SecondaryBrushOut = nullptr;
	SecondaryColorOut = FSlateColor::UseForeground();
}

TSharedPtr<FAnimNextSchemaAction_Function> FFunctionDragDropOp::GetAction() const
{
	if (SourceAction.IsValid())
	{
		return StaticCastSharedPtr<FAnimNextSchemaAction_Function>(SourceAction);
	}

	return nullptr;
}

void FVariableDragDropOp::GetDefaultStatusSymbol(const FSlateBrush*& PrimaryBrushOut, FSlateColor& IconColorOut, FSlateBrush const*& SecondaryBrushOut, FSlateColor& SecondaryColorOut) const
{	
	if (SourceAction.IsValid())
	{
		PrimaryBrushOut = StaticCastSharedPtr<FAnimNextSchemaAction_Variable>(SourceAction)->GetIconBrush();
		IconColorOut = StaticCastSharedPtr<FAnimNextSchemaAction_Variable>(SourceAction)->GetIconColor();
	}
	SecondaryBrushOut = nullptr;
	SecondaryColorOut = FSlateColor::UseForeground();
}

TSharedPtr<FCategoryDragDropOp> FCategoryDragDropOp::New(TSharedPtr<FOutlinerCategoryItem> InEntry)
{
	TSharedPtr<FCategoryDragDropOp> NewOp = MakeShared<FCategoryDragDropOp>();
	NewOp->WeakItem = InEntry;

	NewOp->CurrentHoverText = FText::FromString(InEntry->CategoryName);
	NewOp->SetupDefaults();
	NewOp->Construct();

	return NewOp;
}

}

#undef LOCTEXT_NAMESPACE
