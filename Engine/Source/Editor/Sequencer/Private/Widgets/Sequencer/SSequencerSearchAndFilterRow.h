// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MVVM/ViewModelPtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SSequencerSearchBox;
class FExtender;
class FSequencer;
class FSequencerFilterBar;

namespace UE::Sequencer
{
class FLinkedFilterViewModel;
class IOutlinerExtension;
class SSearchAndFilterWidget;

/** The row of widgets displayed above the Sequence tree view. */
class SSequencerSearchAndFilterRow : public SCompoundWidget
{
public:
	
	SLATE_BEGIN_ARGS(SSequencerSearchAndFilterRow){}
		
		/** Used to generate the subwidgets */
		SLATE_ARGUMENT(TWeakPtr<FSequencer>, Sequencer)

		/** 
		 * Determines the filtering widgets displayed. 
		 * Some widgets are stateful, e.g. the search box keeps a search history that should be different between the modes.
		 */
		SLATE_ARGUMENT(TSharedPtr<FLinkedFilterViewModel>, FilterViewModel)
		
		/** External extenders for the add button menu. */
		SLATE_ATTRIBUTE(TSharedPtr<FExtender>, ExtenderForAddMenu)
		
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	
	/** @return The search box that is currently being displayed. */
	TSharedPtr<SSequencerSearchBox> GetActiveSearchBox() const;
	
private:
	
	/** Used to update Sequencer's filters. */
	TWeakPtr<FSequencer> WeakSequencer;
	
	/** The widget displaying the search bar, and other filter widgets. */
	TSharedPtr<SSearchAndFilterWidget> FilterRow;

	/** Filter model for Sequencer. */
	TSharedPtr<FLinkedFilterViewModel> SequencerFilterModel;
	/** Content displayed when ELinkedFilterMode::Linked */
	TSharedPtr<SSearchAndFilterWidget> LinkedFilterWidgets;
	/** Content displayed when ELinkedFilterMode::Instanced */
	TSharedPtr<SSearchAndFilterWidget> InstancedFilterWidgets;
	
	/** @return The filtering widget. */
	TSharedRef<SWidget> MakeFilterContent(const FArguments& InArgs);
	
	/** Propagates changes in the search widget to the filter system */
	void OnSearchTextChanged(const FText& InSearchText);
	
	/** Handles request to scroll the item into view. */
	void ScrollIntoView(const TWeakViewModelPtr<IOutlinerExtension>& InItem);
};
} // namespace UE::Sequencer

