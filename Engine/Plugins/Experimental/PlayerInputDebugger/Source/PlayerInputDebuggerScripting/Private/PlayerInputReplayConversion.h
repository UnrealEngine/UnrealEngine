// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"

struct FInputReplayEvent;
struct FInputReplayFileHeader;
struct FInputReplayStatus;
struct FPlayerInputDebuggerReplayStatus;
struct FPlayerInputDebuggerReplayStatusResponse;
struct FPlayerInputReplayEvent;
struct FPlayerInputReplayFileHeader;

namespace UE::PlayerInputDebugger::Scripting
{
	FPlayerInputReplayEvent ToScriptEvent(const FInputReplayEvent& Event);

	/** Returns false, leaving OutEvent untouched, when Event.Type is out of range or TimeSeconds is negative or not finite. */
	bool FromScriptEvent(const FPlayerInputReplayEvent& Event, FInputReplayEvent& OutEvent);

	FPlayerInputReplayFileHeader ToScriptHeader(const FInputReplayFileHeader& Header);
	FInputReplayFileHeader FromScriptHeader(const FPlayerInputReplayFileHeader& Header);

	FString DescribeEvent(const FPlayerInputReplayEvent& Event);

	FPlayerInputDebuggerReplayStatus ToScriptReplayStatus(const FInputReplayStatus& Status);
	FPlayerInputDebuggerReplayStatus ToScriptReplayStatus(const FPlayerInputDebuggerReplayStatusResponse& Status);
}
