// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#include <string>

namespace JOULE
{
	inline constexpr int32 GScopeLaneShift = 20;

	struct FScopeIdAllocator
	{
		explicit FScopeIdAllocator(int32 Lane = -1)
			: Next(Lane < 0 ? 1 : (Lane + 1) << GScopeLaneShift)
		{
		}

		int32 Alloc()
		{
			return Next++;
		}

		/** The next id handed out */
		int32 Next;
	};

	struct FSolveScope
	{
		/** This scope's viz id, 0 for the main scope */
		int32 Id = 0;

		/** Enclosing scope id, -1 at the root */
		int32 Parent = -1;

		/** Nesting depth */
		int32 Depth = 0;

		/** Viewer label */
		std::string Label = "main";

		/** Partition chart index this scope solves */
		int32 Chart = -1;

		/** The run's allocator for nested scopes */
		FScopeIdAllocator* Ids = nullptr;
	};
}
