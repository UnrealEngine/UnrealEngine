// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#include <vector>

namespace JOULE
{
	struct FSlit
	{
		/** Vertex the cut path is grown from */
		int32 SeedVert = -1;
	};

	struct FCutTrace
	{
		/** Field distortion after the init solve and after every committed cut */
		std::vector<double> Joule;

		/** Symmetric Dirichlet distortion at the same steps */
		std::vector<double> Sd;

		/** Connected components at the same steps */
		std::vector<int32> Comps;

		/** The committed slits, in order */
		std::vector<FSlit> Slits;
	};
}
