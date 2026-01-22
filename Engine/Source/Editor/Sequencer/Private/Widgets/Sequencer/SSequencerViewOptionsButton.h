// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FSequencer;
class FSequencerViewOptionsMenu;

namespace UE::Sequencer
{
/** Implements view options for Sequencer. */
class SSequencerViewOptionsButton : public SCompoundWidget
{
public:
	
	SLATE_BEGIN_ARGS(SSequencerViewOptionsButton){}
		/** Used to generate the content of the view options. */
		SLATE_ARGUMENT(TWeakPtr<FSequencer>, Sequencer)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	
private:
	
	/** Used to implement some items in the view options. */
	TWeakPtr<FSequencer> WeakSequencer;
	/** Used to generate the content of the view options. */
	TSharedPtr<FSequencerViewOptionsMenu> ViewOptionsMenu;
};
} // namespace UE::Sequencer

