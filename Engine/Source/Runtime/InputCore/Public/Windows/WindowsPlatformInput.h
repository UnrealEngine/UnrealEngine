// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "GenericPlatform/GenericPlatformInput.h"

struct FWindowsPlatformInput : FGenericPlatformInput
{
	static INPUTCORE_API uint32 GetKeyMap( uint32* KeyCodes, FString* KeyNames, uint32 MaxMappings );
	static INPUTCORE_API uint32 GetCharKeyMap(uint32* KeyCodes, FString* KeyNames, uint32 MaxMappings);
	static INPUTCORE_API bool BuildKeyRemapTableFromUSToCurrentKeyboardLayout(TMap<FKey, FKey>& OutRemapTable);
	static INPUTCORE_API FString GetCurrentKeyboardLayoutId();
};

typedef FWindowsPlatformInput FPlatformInput;
