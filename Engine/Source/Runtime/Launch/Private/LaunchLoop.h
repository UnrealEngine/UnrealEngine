// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LaunchEngineLoop.h"

// The old flow does not link MainLoop.
#if UE_LAUNCH_STEP_LOOP

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "MainLoop.h"

// The loop FEngineLoop runs its converted steps through. Its context is the process: the command line is FCommandLine.
extern UE::MainLoop::FLoop& GLaunchLoop;

// Watches the log for the -testexit= phrases.
void LaunchAddTestExit(TArray<FString>&& ExitPhrases);

// Exits the process when the log has shown a -testexit= phrase. Called once a tick.
void LaunchCheckTestExit();

#endif // UE_LAUNCH_STEP_LOOP
