// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "LaunchEngineLoop.h"
#include "Misc/DirectHeaderCompiling.h"

#if !UE_DIRECT_HEADER_COMPILING(RequiredProgramMainCPPInclude)
// this is highly sketchy, but we need some stuff from the engine loop
#if UE_LAUNCH_STEP_LOOP
#include "Runtime/Launch/Private/LaunchLoop.cpp"
#else
#include "Runtime/Launch/Private/ToBeDeletedLaunchEngineLoop.cpp"
#endif
#endif
