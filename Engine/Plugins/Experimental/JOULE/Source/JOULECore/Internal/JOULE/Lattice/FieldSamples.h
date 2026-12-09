// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"

#include "HAL/Platform.h"

#include <vector>

namespace JOULE
{
	struct FFieldSample
	{
		/** Source triangle (the back-map per-tri consumers need). */
		int32 Tri = -1;

		/** Barycentric coords on Tri. */
		Vec3 Bary = Vec3::Zero();

		/** World position. */
		Vec3 Pos = Vec3::Zero();

		/** Represented area (totalArea / N; = triangle area when legacy). */
		double Area = 0.0;
	};

	struct FFieldSampleConfig
	{
		/** Total samples drawn from the area CDF. <= 0 -> the legacy one-centroid-per-triangle rule. */
		int32 TotalSamples = 0;

		/** RNG seed. Fixed by default so the draw is reproducible across cache rebuilds. */
		int32 Seed = 12345;
	};

	void UniformBarycentric(double R1, double R2, Vec3& OutBary);

	std::vector<FFieldSample> BuildFieldSamples(const MatX& VRest, const MatXi& F, const FFieldSampleConfig& Config);
}
