// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Grid.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

namespace JOULE
{
	struct FLatticeFrame
	{
		bool IsSet() const
		{
			return Res > 0 && Scale > 0.0;
		}

		FVoxelGrid Grid() const
		{
			JOULE_CHECK(IsSet());
			return FVoxelGrid{PMin, Scale, Res};
		}

		/** Root box width in world units */
		double RootWidth() const
		{
			JOULE_CHECK(IsSet());
			return Res / Scale;
		}

		/** Root resolution, 0 until the first lattice build reads it from the config */
		int32 Res = 0;

		/** Grid origin, the lo corner of cell (0,0,0) */
		Vec3 PMin = Vec3::Zero();

		/** Voxels per world unit */
		double Scale = 0.0;

		/** Inherited from a parent chart; a frozen frame is never refit to the mesh */
		bool bFrozen = false;
	};
}
