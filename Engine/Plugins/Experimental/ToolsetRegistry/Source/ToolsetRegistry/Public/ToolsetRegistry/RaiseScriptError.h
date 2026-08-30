// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

namespace UE::ToolsetRegistry
{
	// Editor targets use UKismetSystemLibrary, Program targets broadcast a script exception, and other runtime targets log the error.
	TOOLSETREGISTRY_API void RaiseScriptError(const FString& ErrorMessage = FString(TEXT("An error occurred")));
}
