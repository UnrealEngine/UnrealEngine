// Copyright Epic Games, Inc. All Rights Reserved.

#include "Unix/UnixPlatformGuid.h"

FGuid FUnixPlatformGuid::CreateGuid()
{
	// Fall back to a random GUID when the time-based one is invalid, so that FGuid::NewGuid() always returns a valid GUID.
	const FGuid Guid = FGuid::NewGuidFromTimeAndRandom();
	if (LIKELY(Guid.IsValid()))
	{
		return Guid;
	}
	return FGuid::NewGuidFromRandom();
}

FGuid FUnixPlatformGuid::CreateGuidFromTimeAndRandom()
{
	return FGuid::NewGuidFromTimeAndRandom();
}

FGuid FUnixPlatformGuid::CreateGuidFromRandomOnly()
{
	return FGuid::NewGuidFromRandom();
}
