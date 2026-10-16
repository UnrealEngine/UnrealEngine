// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleEditorFunctions.h"
#include "DoodleEditorCommands.h"
#include "DoodleEditorStyle.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Styling/AppStyle.h"

namespace UE::Doodle
{

FName GetEditorStyleName()
{
	return FEditorStyle::Get().GetStyleSetName();
}

TSharedRef<SWidget> MakeToggleOverlayButton(const FUIAction& InAction)
{
	const FEditorCommands& Commands = FEditorCommands::Get();

	const TSharedRef<FUICommandList> CommandList = MakeShared<FUICommandList>();
	CommandList->MapAction(Commands.ToggleOpenDoodleCanvas, InAction);

	FSlimHorizontalToolBarBuilder ToolBarBuilder(CommandList, FMultiBoxCustomization::None);
	ToolBarBuilder.SetStyle(&FAppStyle::Get(), "NoBackgroundViewportToolbar");
	ToolBarBuilder.SetIsFocusable(false);
	ToolBarBuilder.SetLabelVisibility(EVisibility::Collapsed);
	ToolBarBuilder.BeginStyleOverride("ViewportToolbar.Raised");
	ToolBarBuilder.AddToolBarButton(Commands.ToggleOpenDoodleCanvas);
	ToolBarBuilder.EndStyleOverride();

	return ToolBarBuilder.MakeWidget();
}

} // UE::Doodle
