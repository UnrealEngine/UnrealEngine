// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SDockTab;
struct FSlateBrush;

namespace UE::Insights
{

/** One row of the "How to use it" table: an input (mouse/keyboard action) and its effect. */
struct FPanelHelpInteraction
{
	FText Input;
	FText Effect;
};

/** Content displayed by the panel help popover, in document order. */
struct FPanelHelpContent
{
	FText Title;
	TArray<FText> WhatLines;                    // "What this shows"
	TArray<FText> WhyLines;                     // "Why it's useful"
	TArray<FPanelHelpInteraction> Interactions; // "How to use it"
	TArray<FText> WorkflowSteps;                // "A typical workflow"
	FString DocsUrl;                            // empty = no "Learn more" link
};

DECLARE_DELEGATE_RetVal(FPanelHelpContent, FOnGetPanelHelpContent);

/**
 * A small "(?)" button that opens a non-modal popover explaining the hosting panel
 * (what it shows, why it is useful, how to use it, a typical workflow, docs link).
 * The popover uses the menu stack, so Esc / outside-click dismissal is automatic.
 *
 * Each panel provides its content through the OnGetContent delegate (invoked when the
 * popover opens), so any panel - including ones added by plugins - can host this button
 * without central registration.
 */
class SPanelHelpButton : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPanelHelpButton)
		: _bVisibleOnlyWhenTabWellHidden(false)
		, _BackgroundBrush(nullptr)
	{}
		/** The content source; the button is collapsed if not bound. */
		SLATE_EVENT(FOnGetPanelHelpContent, OnGetContent)
		/**
		 * If true, the button is only visible while the parent tab's tab well is hidden
		 * (i.e. while the tab-header help button has no place to show). Requires SetParentTab().
		 */
		SLATE_ARGUMENT(bool, bVisibleOnlyWhenTabWellHidden)
		/** Optional opaque backing brush, for hosts that paint custom content behind the button. */
		SLATE_ARGUMENT(const FSlateBrush*, BackgroundBrush)
		/** Optional fixed size; makes the button a square of this width and height. */
		SLATE_ARGUMENT(TOptional<float>, FixedSize)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Sets the tab hosting this panel; used to query tab well visibility. Can be called after Construct. */
	void SetParentTab(const TWeakPtr<SDockTab>& InParentTab) { ParentTabWeak = InParentTab; }

private:
	TSharedRef<SWidget> MakeHelpPopover();
	EVisibility GetAutoVisibility() const;

	FOnGetPanelHelpContent OnGetContent;
	TWeakPtr<SDockTab> ParentTabWeak;
};

} // namespace UE::Insights
