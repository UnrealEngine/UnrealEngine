// Copyright Epic Games, Inc. All Rights Reserved.

#include "Unix/UnixPlatformGuid.h"

FGuid FUnixPlatformGuid::CreateGuid()
{
	return FGuid::NewGuidFromTimeAndRandom();
}

FGuid FUnixPlatformGuid::CreateGuidFromTimeAndRandom()
{
	return FGuid::NewGuidFromTimeAndRandom();
}

FGuid FUnixPlatformGuid::CreateGuidFromRandomOnly()
{
	return FGuid::NewGuidFromRandom();
}
