// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"

#include "MaterialTranslatorProfile.generated.h"

// Selects how a material is translated.
UENUM()
enum class EMaterialTranslatorProfile : uint8
{
	// The material translator with its standard semantics.
	Standard,

	// Like Standard, but reproduces the legacy translator's behavior where the two differ, so existing content keeps working.
	Compatibility,

	// Translates with the legacy translator instead of the material translator.
	Legacy,
};
