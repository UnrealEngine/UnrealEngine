// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

namespace UE::MeshPaintingCore
{
	/**
	 * The seam gutter is how many texels past the edge of a UV island a texture backend paints, so that filtering doesn't pull
	 * unpainted texels in along UV seams. A wider gutter reaches neighbouring islands that are closer than that.
	 */
	inline constexpr int32 GMaxSeamGutterTexels = 2;

	inline constexpr int32 GDefaultSeamGutterTexels = 1;
}
