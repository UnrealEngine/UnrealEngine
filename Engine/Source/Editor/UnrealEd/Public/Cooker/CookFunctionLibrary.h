// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

class UObject;

namespace UE::Cook::Internal
{

/**
 * Writes the cooked version of the provided object's package into the Saved folder, in the subfolder
 * defined by DestinationSubfolder. Extra arguments (such as -unversioned) can be provided by
 * CookCommandlineArgs. This function is experimental and may not exactly match the behavior of
 * the cook commandlet. It may change or be removed without deprecation.
 */
UNREALED_API void CookAsset(UObject* Object, const FString& ForPlatform, const FString& DestinationSubfolder,
	const FString& CookCommandlineArgs = FString());

} // namespace UE::Cook::Internal
