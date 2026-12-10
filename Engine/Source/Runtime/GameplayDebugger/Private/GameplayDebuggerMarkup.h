// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Math/Color.h"

namespace UE::GameplayDebugger::Private
{
	/** The markup that draws text in Color: its GColorList name where it has one, else its RGBA value. */
	FString MakeColorTag(const FColor& Color);

	/** The color the HUD draws in at the end of Line when it starts drawing it in StartColor, read with the HUD's own parser. */
	FColor GetColorAfter(const FString& Line, const FColor& StartColor);

	/** Line without its {color} markup, which takes no space on the HUD; a '{' with no '}' after it is kept as text. */
	FString StripColorMarkup(const FString& Line);
}
