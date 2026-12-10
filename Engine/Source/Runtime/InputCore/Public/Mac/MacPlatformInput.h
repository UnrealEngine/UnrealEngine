// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "GenericPlatform/GenericPlatformInput.h"

#define UE_API INPUTCORE_API

struct FMacPlatformInput : FGenericPlatformInput
{
	static UE_API uint32 GetKeyMap( uint32* KeyCodes, FString* KeyNames, uint32 MaxMappings );
	static UE_API uint32 GetCharKeyMap(uint32* KeyCodes, FString* KeyNames, uint32 MaxMappings);
	static UE_API FKey GetPlatformDeleteKey();
	static UE_API uint32 GetMacNativeModifierKeyCode(uint32 ModifierKeyCode);
};

typedef FMacPlatformInput FPlatformInput;

#undef UE_API
