// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "HAL/Platform.h"

namespace AudioModulationInsights
{
    /*
    * Note: The following mirrors data from Engine/Plugins/Runtime/AudioModulation
    *
    * Duplication is required as AudioInsights cannot depend on any engine code
    * As it must be able to run in standalone (where engine code is not available)
    * 
    * Caution: Since this means we no longer have a single source of truth
    * We must maintain this data if the underlying engine types change
    */

    using FBusId = uint32;          // mirrors FBusId: Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/SoundControlBusProxy.h
    using FModulatorId = uint32;    // mirrors FModulatorId: Engine/Source/Runtime/AudioExtensions/Public/IAudioModulation.h

} // namespace AudioModulationInsights
