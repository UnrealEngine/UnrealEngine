// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

namespace UE::ToolsetRegistry
{
	// Raises a script exception on the current BP stack frame with the given message.
	// Same broadcast path as UKismetSystemLibrary::RaiseScriptError
	void RaiseScriptError(const FString& ErrorMessage = FString(TEXT("An error occurred")));
}
