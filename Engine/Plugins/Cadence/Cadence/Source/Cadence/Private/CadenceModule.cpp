// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleManager.h"

/** No engine-wide registration: all setup is per world through subsystems; loads at PreDefault so the input CVars and player-input class exist before the first PlayerController. */
IMPLEMENT_MODULE(FDefaultModuleImpl, Cadence)
