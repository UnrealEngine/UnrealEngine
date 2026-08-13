// Copyright Epic Games, Inc. All Rights Reserved.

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
