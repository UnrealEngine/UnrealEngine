// Copyright Epic Games, Inc. All Rights Reserved.

#include "WaterCommon.h"

#include "HAL/IConsoleManager.h"

namespace WaterDisplacementBounds
{
	static TAutoConsoleVariable<float> CVarMaxHorizontalDisplacement(
		TEXT("r.Water.MaxHorizontalDisplacement"),
		512.0f,
		TEXT("Conservative bound (cm) on horizontal water surface displacement. Pads the page and input culls so waves displaced into view from just outside a footprint aren't culled."),
		ECVF_RenderThreadSafe);

	float GetMaxHorizontalDisplacement()
	{
		return CVarMaxHorizontalDisplacement.GetValueOnAnyThread();
	}
}
