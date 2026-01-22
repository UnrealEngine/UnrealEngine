// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SSequencerCustomTextFilterDialog.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FSequencerFilterBar;
class ISequencerFilterBar;
class SSequencerSearchBox;

namespace UE::Sequencer
{
/** Contains widgets for searching and filtering the Sequencer tree view. */
class SSearchAndFilterWidget : public SCompoundWidget
{
public:
	
	SLATE_BEGIN_ARGS(SSearchAndFilterWidget){}
		/** Invoked when the search text changes. */
		SLATE_EVENT(FOnTextChanged, OnSearchTextChanged)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<FSequencerFilterBar>& InFilterBar);

private:
	
	/** The filter bar that is being displayed. */
	TSharedPtr<FSequencerFilterBar> FilterBar;
	
	/** Invoked when the search text changes. */
	FOnTextChanged OnSearchTextChanged;
	
	void SetSearchText(const FText& InSearchText);
	
	void OnOutlinerSearchChanged(const FText& InSearchText);
	void OnOutlinerSearchCommitted(const FText& InSearchText, ETextCommit::Type Arg);
	void OnOutlinerSearchSaved(const FText& InSearchText);
};
} // namespace UE::Sequencer

