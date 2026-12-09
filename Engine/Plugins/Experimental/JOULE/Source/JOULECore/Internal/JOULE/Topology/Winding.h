// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Topology/CDTriangulation.h"
#include "HAL/Platform.h"

#include <array>
#include <utility>
#include <vector>

namespace JOULE
{
	inline void OrientFacesCcw(const std::vector<FPoint>& Verts, std::vector<std::array<int32, 3>>& Faces)
	{
		for (std::array<int32, 3>& Face : Faces)
		{
			const double DoubleArea = 
				(Verts[Face[1]][0] - Verts[Face[0]][0]) * (Verts[Face[2]][1] - Verts[Face[0]][1]) -
				(Verts[Face[1]][1] - Verts[Face[0]][1]) * (Verts[Face[2]][0] - Verts[Face[0]][0]);

			if (DoubleArea < 0)
			{
				std::swap(Face[1], Face[2]);
			}
		}
	}
}
