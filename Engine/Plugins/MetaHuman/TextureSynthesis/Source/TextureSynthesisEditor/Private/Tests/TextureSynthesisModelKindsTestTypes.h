// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"

#include "TextureSynthesisModelKindsTestTypes.generated.h"

/** An outputs enum in the pattern of the MetaHuman enums: a hidden entry and a hidden Count, which are no outputs. */
UENUM()
enum class ETextureSynthesisModelKindsTestOutput : uint8
{
	Basecolor UMETA(DisplayName = "Base Color"),
	Normal,
	Debug UMETA(Hidden),
	Count UMETA(Hidden),
};
