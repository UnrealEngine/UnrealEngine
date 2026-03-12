// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "FilterBarFlags.h"
#include "HAL/Platform.h"
#include "Misc/NotNull.h"

class FSequencer;

namespace UE::Sequencer
{
/** Init args for FSequencerFilterBar. */
struct FFilterBarInitArgs
{
	/** The Sequencer this filter bar is interacting with */
	TNotNull<FSequencer*> Sequencer;
	
	/**
	 * Used for per filter bar instance config.
	 * This is relevant for the settings to use for reading and saving config.
	 * @see FSequencerFilterBarConfig, USequencerSettings::FindTrackFilterBar, FSequencerFilterBar::GetIdentifier.
	 */
	FString SubIdentifier;
	
	/** Affects how filtering is performed. */
	EFilterFlags Flags = EFilterFlags::None;

	explicit FFilterBarInitArgs(FSequencer& InSequencer UE_LIFETIMEBOUND, const FString& InSubIdentifier, EFilterFlags InFlags = EFilterFlags::None)
		: Sequencer(&InSequencer)
		, SubIdentifier(InSubIdentifier)
		, Flags(InFlags)
	{}
};
} // namespace UE::Sequencer
