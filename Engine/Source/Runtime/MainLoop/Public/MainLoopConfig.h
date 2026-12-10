// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#define UE_API MAINLOOP_API

// The config system, for the Config step and for Launch, which runs these from its own init and exit.
namespace UE::MainLoop
{

UE_API void InitConfig();
// Boot hotfix cvars, platform compatibility rules, trace presets and the IniSystemReady delayed registrations.
UE_API void ApplyBootConfig();
UE_API void ExitConfig();

} // namespace UE::MainLoop

#undef UE_API
