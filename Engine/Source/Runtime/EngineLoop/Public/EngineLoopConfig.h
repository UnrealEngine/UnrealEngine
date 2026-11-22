// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#define UE_API ENGINELOOP_API

// The config system, for the Config step and for Launch, which runs these from its own init and exit.
namespace UE::EngineLoop
{

UE_API void InitConfig();
// Boot hotfix cvars, platform compatibility rules, trace presets and the IniSystemReady delayed registrations.
UE_API void ApplyBootConfig();
UE_API void ExitConfig();

} // namespace UE::EngineLoop

#undef UE_API
