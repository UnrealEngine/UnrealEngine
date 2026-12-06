// Copyright Epic Games, Inc. All Rights Reserved.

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
