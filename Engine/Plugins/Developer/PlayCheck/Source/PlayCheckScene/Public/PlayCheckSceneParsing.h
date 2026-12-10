// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

// Strict parsing for console arguments, shared by the PlayCheck and PlayCheckScene console commands.
namespace UE::PlayCheckScene
{
	/**
	 * Parses one finite number. FString::IsNumeric rejects 'nan' and 'inf' outright, which is where the non-finite
	 * hole has to be closed: a not-a-number passes every later bound check and then never satisfies its own expiry.
	 */
	PLAYCHECKSCENE_API bool ParseFiniteNumber(const FString& Text, double& OutValue);

	/**
	 * Parses one whole number, refusing anything Atoi would quietly turn into another value: a typo into 0, or an
	 * out-of-range number into a saturated 2147483647. Parsed in 64 bits and range-checked before it is narrowed.
	 */
	PLAYCHECKSCENE_API bool ParseWholeNumber(const FString& Text, int32& OutValue);

	/** Exactly 0, 1, true or false. A lenient parse would read a typo as false and silently switch something off. */
	PLAYCHECKSCENE_API bool ParseFlag(const FString& Text, bool& OutValue);
}
