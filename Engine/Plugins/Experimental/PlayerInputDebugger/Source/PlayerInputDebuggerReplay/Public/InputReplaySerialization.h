// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "InputReplayTypes.h"

/**
 * JSON Lines serialization for input replay files.
 *
 * A recording is a UTF-8 text file: one JSON object per line. The first line
 * is the header (discriminated by "Header"); every following line is one
 * event. Line-oriented output is deliberate - the writer appends and flushes
 * as it goes, so a recording survives the crash it was capturing up to the
 * last flushed event, and a truncated final line parses as a clean EOF.
 */
namespace UE::InputReplay
{
	PLAYERINPUTDEBUGGERREPLAY_API FString HeaderToJsonLine(const FInputReplayFileHeader& Header);

	PLAYERINPUTDEBUGGERREPLAY_API FString EventToJsonLine(const FInputReplayEvent& Event);

	/** Returns false when the line is not a valid header (wrong discriminator or unsupported version). */
	PLAYERINPUTDEBUGGERREPLAY_API bool TryParseHeaderLine(const FString& Line, FInputReplayFileHeader& OutHeader);

	/** Returns false for malformed or unrecognized lines; callers skip those rather than abort. */
	PLAYERINPUTDEBUGGERREPLAY_API bool TryParseEventLine(const FString& Line, FInputReplayEvent& OutEvent);
}
