// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/Commands/Commands.h"

namespace UE::Doodle
{

class FSequencerCommands : public TCommands<FSequencerCommands>
{
public:
	FSequencerCommands();

	//~ Begin TCommands
	virtual void RegisterCommands() override;
	//~ End TCommands

	/** Adds the doodle drawing to the opened level sequence */
	TSharedPtr<FUICommandInfo> AddToLevelSequence;
};

} // UE::Doodle
