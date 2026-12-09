// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Reduce/Reduce.h"
#include "HAL/Platform.h"

#include <vector>

namespace JOULE
{
	struct FInputWeld
	{
		void Build(const MatX& InRest, const MatXi& InF);

		/** Compacted rest positions */
		MatX Rest;

		/** Compacted faces */
		MatXi F;

		/** Compacted vertex -> original input vertex (its representative) */
		std::vector<int32> OriginalOf;

		/** Original input vertex -> compacted vertex, -1 when no kept face references it */
		std::vector<int32> WeldedOf;

		/** Compacted face -> original input face */
		std::vector<int32> FaceOf;

		/** Input face corner -> compacted vertex it landed on */
		std::vector<int32> CornerOf;

		/** Reduce repair counts over the input */
		FInputRepairStats Repair;

		/** Whether the repair changed the input's topology */
		bool bChanged = false;
	};
}
