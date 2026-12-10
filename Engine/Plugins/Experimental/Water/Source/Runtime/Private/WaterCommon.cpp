// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
