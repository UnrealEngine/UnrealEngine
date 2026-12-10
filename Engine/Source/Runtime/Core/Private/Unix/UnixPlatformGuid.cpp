// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
