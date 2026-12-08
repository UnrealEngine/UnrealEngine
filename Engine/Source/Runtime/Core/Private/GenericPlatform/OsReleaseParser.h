// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"

namespace UE::Core::Private
{

/**
 * Parses the KEY=VALUE lines of an os-release(5) style file.
 */
TMap<FString, FString> ParseOsReleaseLines(TConstArrayView<FString> Lines);

} // namespace UE::Core::Private
