// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "LaunchEngineLoop.h"
#include "MainLoop.h"

// The loop FEngineLoop runs its converted steps through. Its context is the process: the command line is FCommandLine.
extern UE::MainLoop::FLoop& GLaunchLoop;

// Watches the log for the -testexit= phrases.
void LaunchAddTestExit(TArray<FString>&& ExitPhrases);

// Exits the process when the log has shown a -testexit= phrase. Called once a tick.
void LaunchCheckTestExit();
