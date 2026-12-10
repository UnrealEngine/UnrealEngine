// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Templates/ValueOrError.h"

#define UE_API CHARACTEREDITTOOLS_API

struct FInstancedPropertyBag;

namespace UE::CharacterEditTools::PropertyBag
{
	/**
	 * For the script functions that set typed values. Copies into InOutTarget each value of InValues that differs from
	 * InBaseline's value of the same name, so that a whole bag read from a tool changes only what the script edited.
	 * Returns the reason, as the end of a script error, when InValues is empty or one of its values has no counterpart,
	 * has another type, is not a finite number, or is outside the ClampMin and ClampMax authored for it. InOutTarget
	 * may then hold some of the values.
	 */
	UE_API TValueOrError<void, FString> MergeChangedValues(
		const FInstancedPropertyBag& InValues,
		const FInstancedPropertyBag& InBaseline,
		FInstancedPropertyBag& InOutTarget);
}

#undef UE_API
