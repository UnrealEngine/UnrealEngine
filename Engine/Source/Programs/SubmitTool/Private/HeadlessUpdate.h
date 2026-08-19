// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

// Runs the headless -update flow: asks Horde for the latest SubmitTool, downloads it, hands the swap
// to the platform update script and exits. No Slate UI, no Perforce changelist, no validators.
// Emits the JSON Lines events documented in HeadlessUpdate.cpp and returns the process exit code.
// Call only when -update is on the command line.
int32 HeadlessUpdateLoop();
