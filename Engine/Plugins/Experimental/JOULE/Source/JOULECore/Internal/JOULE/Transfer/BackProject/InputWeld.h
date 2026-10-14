// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <array>
#include <vector>

namespace JOULE
{
	inline constexpr double GInputWeldQuant = 1e9;
	inline constexpr double GInputWeldCrackTolRel = 2e-5;

	struct FQuantizedVertex
	{
		bool operator<(const FQuantizedVertex& Other) const
		{
			return Key != Other.Key ? Key < Other.Key : Vert < Other.Vert;
		}

		/** Quantized rest position */
		std::array<int64, 3> Key = {0, 0, 0};

		/** Input vertex */
		int32 Vert = 0;
	};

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

		/** Vertices fused by exact coincidence */
		int32 NumExactWelds = 0;

		/** Boundary vertices fused across a hairline crack */
		int32 NumCrackWelds = 0;

		/** Faces the weld made degenerate */
		int32 NumDroppedFaces = 0;
	};
}
