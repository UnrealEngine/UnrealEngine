// Copyright Epic Games, Inc. All Rights Reserved.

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
	FString HeaderToJsonLine(const FInputReplayFileHeader& Header);

	FString EventToJsonLine(const FInputReplayEvent& Event);

	/** Returns false when the line is not a valid header (wrong discriminator or unsupported version). */
	bool TryParseHeaderLine(const FString& Line, FInputReplayFileHeader& OutHeader);

	/** Returns false for malformed or unrecognized lines; callers skip those rather than abort. */
	bool TryParseEventLine(const FString& Line, FInputReplayEvent& OutEvent);
}
