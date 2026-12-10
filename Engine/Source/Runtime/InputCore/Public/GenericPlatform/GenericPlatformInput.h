// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "HAL/Platform.h"
#include "InputCoreTypes.h"

class FString;

struct FGenericPlatformInput
{
public:
	inline static uint32 GetKeyMap( uint32* KeyCodes, FString* KeyNames, uint32 MaxMappings )
	{
		return 0;
	}

	inline static uint32 GetCharKeyMap(uint32* KeyCodes, FString* KeyNames, uint32 MaxMappings)
	{
		return 0;
	}

	/** Remap a given key to something else if necessary. */
	inline static FKey RemapKey(FKey Key) { return Key; }

	/**
	 * Build the table that maps keys from their US-QWERTY physical positions to the keys at the same
	 * physical positions on the current OS keyboard layout.
	 */
	inline static bool BuildKeyRemapTableFromUSToCurrentKeyboardLayout(TMap<FKey, FKey>& OutRemapTable)
	{
		OutRemapTable.Reset();
		return false;
	}

	/**
	 * Identifier of the OS keyboard layout that is active, in the platform's own notation. Empty when the
	 * platform has no concept of a switchable layout.
	 */
	inline static FString GetCurrentKeyboardLayoutId()
	{
		return FString();
	}

	static FKey GetGamepadAcceptKey()
	{
		return EKeys::Gamepad_FaceButton_Bottom;
	}

	static FKey GetGamepadBackKey()
	{
		return EKeys::Gamepad_FaceButton_Right;
	}

	static FKey GetPlatformDeleteKey()
	{
		return EKeys::Delete;
	}

protected:
	/**
	* Retrieves some standard key code mappings (usually called by a subclass's GetCharKeyMap)
	*
	* @param OutKeyMap Key map to add to.
	* @param bMapUppercaseKeys If true, will map A, B, C, etc to EKeys::A, EKeys::B, EKeys::C
	* @param bMapLowercaseKeys If true, will map a, b, c, etc to EKeys::A, EKeys::B, EKeys::C
	*/
	static INPUTCORE_API uint32 GetStandardPrintableKeyMap(uint32* KeyCodes, FString* KeyNames, uint32 MaxMappings, bool bMapUppercaseKeys, bool bMapLowercaseKeys);
};
