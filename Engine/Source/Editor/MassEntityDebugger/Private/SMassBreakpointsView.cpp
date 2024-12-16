// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMassBreakpointsView.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/SBoxPanel.h"
#include "MassDebugger.h"
#include "MassDebuggerModel.h"

#define LOCTEXT_NAMESPACE "SMassDebugger"


//----------------------------------------------------------------------//
// SMassBreakpointsView
//----------------------------------------------------------------------//
void SMassBreakpointsView::Construct(const FArguments& InArgs, TSharedRef<FMassDebuggerModel> InDebuggerModel)
{
	Initialize(InDebuggerModel);

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(5)
		[
			SNew(SButton)
			.Text(LOCTEXT("AddWriteBreakpoint", "Add Write Breakpoint"))
			.OnClicked(this, &SMassBreakpointsView::HandleAddWriteBreakpointClicked)
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(5)
		[
			SNew(SButton)
			.Text(LOCTEXT("ClearAllBreakpoints", "Clear All Breakpoints"))
			.OnClicked(this, &SMassBreakpointsView::ClearBreakpointsClicked)
		]
	];
}

FReply SMassBreakpointsView::HandleAddWriteBreakpointClicked()
{
#if WITH_MASSENTITY_DEBUG
	FMassDebugger::BreakOnFragmentWriteForSelectedEntity(DebuggerModel->GetSelectedFragment()); 
#endif
	return FReply::Handled();
}

FReply SMassBreakpointsView::ClearBreakpointsClicked()
{
#if WITH_MASSENTITY_DEBUG
	FMassDebugger::ClearAllBreakpoints();
#endif
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE

