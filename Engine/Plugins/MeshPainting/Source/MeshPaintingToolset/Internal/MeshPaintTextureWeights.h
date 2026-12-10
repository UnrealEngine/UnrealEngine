// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Color.h"

namespace UE::MeshPaintingToolset
{
	/** The vertex color that paints texture weight InWeightIndex of InNumWeights (2 to 5) at full strength. */
	FLinearColor GenerateColorForTextureWeight(const int32 InNumWeights, const int32 InWeightIndex);
}
