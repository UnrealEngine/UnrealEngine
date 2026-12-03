// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Math/Color.h"

namespace UE::MeshPaintingToolset
{
	/** The vertex color that paints texture weight InWeightIndex of InNumWeights (2 to 5) at full strength. */
	FLinearColor GenerateColorForTextureWeight(const int32 InNumWeights, const int32 InWeightIndex);
}
