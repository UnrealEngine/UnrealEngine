// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class ISequencer;

/** Utility functions for the custom Sequencer used by the Cine Assembly Schema */
struct FCineAssemblySchemaSequencerUtilities
{
public:
	static void CreateCamera(TSharedRef<ISequencer> Sequencer);
};
