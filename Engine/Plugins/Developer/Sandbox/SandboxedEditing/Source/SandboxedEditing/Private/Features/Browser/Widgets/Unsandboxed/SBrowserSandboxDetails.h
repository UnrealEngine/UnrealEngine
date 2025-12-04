// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::SandboxedEditing
{
class FSandboxMetaDataViewModel;

/** Shows details for a sandbox in the browser widget. Handles showing text such as "select sandbox to view details", etc. */
class SBrowserSandboxDetails : public SCompoundWidget
{
public:
	
	SLATE_BEGIN_ARGS(SBrowserSandboxDetails){}
		/** Path to the sandbox for which the description is being edited. Returning unset disables the edit box. */
		SLATE_ATTRIBUTE(TOptional<FString>, SandboxPath)
		/** The number of selected sandboxes. Relevant for the content displayed. */
		SLATE_ATTRIBUTE(int32, NumSelected)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<FSandboxMetaDataViewModel>& InMetaDataViewModel);
	
private:
	
	/** Gets the number of selected items. Determines the content displayed. */
	TAttribute<int32> NumSelectedAttr;
	
	/** @return The widget switcher that switches between the different messages and actual details content. */
	TSharedRef<SWidget> MakeWidgetSwitcherContent(const FArguments& InArgs, const TSharedRef<FSandboxMetaDataViewModel>& InMetaDataViewModel);
	
	/** @return Index for widget switcher to display. Determined by how many items are selected. */
	int32 GetWidgetIndex() const;
};
}
