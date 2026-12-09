// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#include <vector>

namespace JOULE
{
	struct FProlongation
	{
		/** Corner-slot DOFs (SlotDofs output count) = P rows; what CornerIdx/VDof index. */
		int32 NumSlots = 0;

		/** Real master DOFs = P cols; the dimension the carried field U lives in. */
		int32 NumMasters = 0;

		/** NumSlots + 1. */
		std::vector<int32> RowPtr;

		/** One entry per non-zero. */
		std::vector<int32> Master;

		/** One entry per non-zero. */
		std::vector<double> Weight;
	};
}
