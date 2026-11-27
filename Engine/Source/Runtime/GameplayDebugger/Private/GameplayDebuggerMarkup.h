// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

namespace UE::GameplayDebugger::Private
{
	/** Line without its {color} markup, which takes no space on the HUD; a '{' with no '}' after it is kept as text. */
	FString StripColorMarkup(const FString& Line);
}
