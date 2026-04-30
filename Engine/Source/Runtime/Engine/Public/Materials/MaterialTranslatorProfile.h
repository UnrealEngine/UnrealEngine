// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectMacros.h"

#include "MaterialTranslatorProfile.generated.h"

// Selects the behavioral profile the new material translator follows when translating a material.
// The profile is only meaningful when the new translator is enabled for the asset.
UENUM()
enum class EMaterialTranslatorProfile : uint8
{
	// The translator aims to reproduce the legacy translator's behavior, to preserve
	// full backwards compatibility with existing content.
	Compatibility,

	// The translator is free to deviate from the legacy translator for better, stricter semantics.
	// Backwards compatibility with the legacy output is not guaranteed.
	Strict,
};
