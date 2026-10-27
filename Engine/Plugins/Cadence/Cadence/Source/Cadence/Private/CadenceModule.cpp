// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

/** No engine-wide registration: all setup is per world through subsystems; loads at PreDefault so the input CVars and player-input class exist before the first PlayerController. */
IMPLEMENT_MODULE(FDefaultModuleImpl, Cadence)
