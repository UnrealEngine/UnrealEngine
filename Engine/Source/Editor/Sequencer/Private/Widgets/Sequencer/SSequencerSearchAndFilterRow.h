// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FExtender;
class FSequencer;
class FSequencerFilterBar;

namespace UE::Sequencer
{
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
	
	void OnSearchTextChanged(const FText& InSearchText);
};
} // namespace UE::Sequencer

