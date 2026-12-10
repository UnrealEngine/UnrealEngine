// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"

#if WITH_EDITOR

namespace UE::Cook
{

/**
 * Returns the tokens of CommandLine whose form is Name, -Name, Name=Value or -Name=Value (case-insensitive) for any Name
 * in ArgumentNames, in commandline order and separated by spaces. Names are given without the leading '-'.
 * Tokens are read with FParse::Token, so quoted values stay inside their token.
 *
 * Used to hash the commandline arguments that change cooked output, e.g. into the cook's global dependencies or into a
 * class's AppendToClassSchema. Only the matching tokens are returned because CookWorkers rebuild their commandline from
 * the CookCoordinator's, adding and removing other tokens; the coordinator and workers must compute the same hash.
 */
COREUOBJECT_API FString GetStrippedCommandLine(const TCHAR* CommandLine, TConstArrayView<FStringView> ArgumentNames);

} // namespace UE::Cook

#endif // WITH_EDITOR
