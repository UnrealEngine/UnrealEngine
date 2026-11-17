// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectMacros.h"

#include "UAFBlendRotationSpace.generated.h"

// The space a two-pose blend blends rotations in.
UENUM(BlueprintType)
enum class EUAFBlendRotationSpace : uint8
{
	// Blend in the rotation space of the pose being blended in.
	Auto,

	// Blend rotations relative to each bone's parent.
	Local,

	// Blend rotations relative to the component. Only safe with uniform scale.
	Mesh,

	// Blend rotations relative to the root bone, so they follow the root bone's rotation. Only safe with uniform scale.
	Root,
};
