// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MVVM/ViewModelPtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FExtender;
class FSequencer;
class FSequencerFilterBar;

namespace UE::Sequencer
{
class IOutlinerExtension;

/** The row of widgets displayed above the Sequence tree view. */
class SSequencerSearchAndFilterRow : public SCompoundWidget
{
public:
	
	SLATE_BEGIN_ARGS(SSequencerSearchAndFilterRow){}
		
		/** Used to generate the subwidgets */
		SLATE_ARGUMENT(TWeakPtr<FSequencer>, Sequencer)
		
		/** External extenders for the add button menu. */
		SLATE_ATTRIBUTE(TSharedPtr<FExtender>, ExtenderForAddMenu)
		
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	
private:
	
	/** Used to update Sequencer's filters. */
	TWeakPtr<FSequencer> WeakSequencer;
	
	/** Propagates changes in the search widget to the filter system */
	void OnSearchTextChanged(const FText& InSearchText);
	
	/** Handles request to scroll the item into view. */
	void ScrollIntoView(const TWeakViewModelPtr<IOutlinerExtension>& InItem);
};
} // namespace UE::Sequencer

