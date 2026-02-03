// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Filters/SequencerFilterBar.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::Sequencer
{
class SFilterLinkStateSwitcher;
class FLinkedFilterViewModel;

/** Switches between SSequencerFilterBar instances based on the active ELinkedFilterMode. */
class SFilterBarSwitcher : public SCompoundWidget
{
public:
	
	SLATE_BEGIN_ARGS(SFilterBarSwitcher) {}
		/** View-model determines the ELinkedFilterMode driving the displayed content. */
		SLATE_ARGUMENT(TSharedPtr<FLinkedFilterViewModel>, LinkedFilterViewModel)

		/** The layout that determines how the filters are laid out */
		SLATE_ARGUMENT(EFilterBarLayout, FilterBarLayout)
	SLATE_END_ARGS()
	
	void Construct(const FArguments& InArgs);
	
	//~ Begin SWidget
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	//~ End SWidget
	
private:
	
	/** Determines the filter bar that is displayed. */
	TSharedPtr<SFilterLinkStateSwitcher> WidgetSwitcher;
};
} // namespace UE::Sequencer
