// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

namespace UE::Sequencer
{
/** @see ILinkedFilterFactoryViewModel::MakeFilteringModel */
struct FMakeLinkedFilterViewModelArgs
{
	/**
	 * The sub-identifier to used for saving and loading filter entries.
	 * 
	 * The final identifier is the name of the settings (USequencerSettings::GetName) + "." + ConfigSubIdentifier.
	 * Example: "LevelSequencerEditor.Linked", "LevelSequencerEditor.CurveEditor", etc.
	 * 
	 * @see USequencerSettings::TrackFilterBars.
	 */
	FString ConfigSubIdentifier;
	
	explicit FMakeLinkedFilterViewModelArgs(FString InConfigSubIdentifier)
		: ConfigSubIdentifier(MoveTemp(InConfigSubIdentifier))
		{}
};
} // namespace UE::Sequencer
