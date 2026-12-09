// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <array>
#include <vector>

namespace JOULE
{
	struct FLatticeStamp
	{
		/** Root resolution the tree was built at */
		int32 Res = 0;

		/** Frame origin the tree was built in */
		Vec3 PMin = Vec3::Zero();

		/** Voxels per unit the tree was built at */
		double Scale = 0.0;

		/** Rest surface area the tree was built for */
		double Area = -1.0;

		/** Refinement knobs the tree was built under */
		double Tau = -1.0;
		double ErrFloor = -1.0;
		double NormDeg = -1.0;
		int32 Patience = -1;
		int32 MaxDepth = -1;
		bool bBalanced = false;

		/** Refine cells consumed by the tree */
		int32 RefineCount = -1;
	};

	struct FLatticeCarry
	{
		/** Leaves of the last built tree, depth and cell */
		std::vector<std::array<int32, 4>> Leaves;

		/** What that tree was built under */
		FLatticeStamp Stamp;
	};
}
