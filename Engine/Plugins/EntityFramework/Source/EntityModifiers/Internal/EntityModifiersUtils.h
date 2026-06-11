// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogCategory.h"

class UObject;

#define UE_API ENTITYMODIFIERS_API

UE_API DECLARE_LOG_CATEGORY_EXTERN(LogEntityModifiers, Log, All);

namespace verse::Modifiers
{

// Debug helper used to print the object's world's net mode
UE_API FString NetModeToString(const UObject* InWorldObject);

}

#undef UE_API