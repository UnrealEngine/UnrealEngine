// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MVVM/Extensions/IOutlinerExtension.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class ISequencerTrackFilters;
class FSequencer;

namespace UE::Sequencer
{
class FLinkedFilterViewModel;
class ILinkedFilterViewModel;
class SSearchAndFilterWidget;

DECLARE_DELEGATE_OneParam(FScrollIntoView, const TWeakViewModelPtr<IOutlinerExtension>&);

/** The row of widgets displayed above the Curve Editor tree view. */
class SCurveEditorSearchAndFilterRow : public SCompoundWidget
{
public:
	
	SLATE_BEGIN_ARGS(SCurveEditorSearchAndFilterRow) {}
		/** Used to generate the subwidgets */
		SLATE_ARGUMENT(TWeakPtr<FSequencer>, Sequencer)
		/** Determines the filtering widgets displayed. */
		SLATE_ARGUMENT(TSharedPtr<FLinkedFilterViewModel>, FilterViewModel)

		/** Gets all items displayed in the tree view. */
		SLATE_ATTRIBUTE(TSet<TWeakViewModelPtr<IOutlinerExtension>>, AllItems)
		/** Gets the items selected in the tree view. */
		SLATE_ATTRIBUTE(TSet<TWeakViewModelPtr<IOutlinerExtension>>, SelectedItems)
		/** Requests that the given item is scrolled into view. */
		SLATE_EVENT(FScrollIntoView, ScrollItemIntoView)
	SLATE_END_ARGS()
	
	void Construct(const FArguments& InArgs);

private:
	
	/** Used to update Sequencer's filters. */
	TWeakPtr<FSequencer> WeakSequencer;
	
	/** Filter model for the Curve Editor. */
	TSharedPtr<ILinkedFilterViewModel> FilterModel;
	
	/** The widget displaying the search bar, and other filter widgets. */
	TSharedPtr<SSearchAndFilterWidget> FilterRow;

	/** @return The filtering widget. */
	TSharedRef<SWidget> MakeFilterContent(const FArguments& InArgs);
	
	void OnSearchTextChanged(const FText& InNewText, TSharedPtr<ISequencerTrackFilters> InFilter);
};
} // namespace UE::Sequencer


