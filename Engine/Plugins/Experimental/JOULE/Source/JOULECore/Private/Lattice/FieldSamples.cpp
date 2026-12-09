// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Lattice/FieldSamples.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

void JOULE::UniformBarycentric(double R1, double R2, Vec3& OutBary)
{
	const double SqrtR1 = std::sqrt(std::max(0.0, R1));
	OutBary = Vec3(1.0 - SqrtR1, SqrtR1 * (1.0 - R2), SqrtR1 * R2);
}

std::vector<JOULE::FFieldSample> JOULE::BuildFieldSamples(const MatX& VRest, const MatXi& F, const FFieldSampleConfig& Config)
{
	const int32 FaceCount = static_cast<int32>(F.rows());
	std::vector<FFieldSample> Samples;

	if (FaceCount == 0)
	{
		return Samples;
	}

	std::vector<double> TriAreas(FaceCount, 0.0);
	double TotalArea = 0.0;
	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		const Vec3 A = VRest.row(F(Tri, 0)).transpose();
		const Vec3 B = VRest.row(F(Tri, 1)).transpose();
		const Vec3 C = VRest.row(F(Tri, 2)).transpose();
		TriAreas[Tri] = 0.5 * ((B - A).cross(C - A)).norm();
		TotalArea += TriAreas[Tri];
	}

	if (Config.TotalSamples <= 0 || TotalArea <= 0.0)
	{
		Samples.reserve(FaceCount);
		for (int32 Tri = 0; Tri < FaceCount; ++Tri)
		{
			const Vec3 A = VRest.row(F(Tri, 0)).transpose();
			const Vec3 B = VRest.row(F(Tri, 1)).transpose();
			const Vec3 C = VRest.row(F(Tri, 2)).transpose();

			FFieldSample Sample;
			Sample.Tri = Tri;
			Sample.Bary = Vec3(1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0);
			Sample.Pos = (A + B + C) / 3.0;
			Sample.Area = TriAreas[Tri];
			Samples.push_back(Sample);
		}

		return Samples;
	}

	const int32 SampleCount = Config.TotalSamples;
	std::mt19937 Generator(static_cast<uint32>(Config.Seed));
	std::discrete_distribution<int32> TriDist(TriAreas.begin(), TriAreas.end());
	std::uniform_real_distribution<double> Uniform(0.0, 1.0);
	const double SampleArea = TotalArea / static_cast<double>(SampleCount);

	Samples.reserve(SampleCount);
	for (int32 i = 0; i < SampleCount; ++i)
	{
		const int32 Tri = TriDist(Generator);
		const double R1 = Uniform(Generator);
		const double R2 = Uniform(Generator);

		Vec3 Bary;
		UniformBarycentric(R1, R2, Bary);

		const Vec3 A = VRest.row(F(Tri, 0)).transpose();
		const Vec3 B = VRest.row(F(Tri, 1)).transpose();
		const Vec3 C = VRest.row(F(Tri, 2)).transpose();

		FFieldSample Sample;
		Sample.Tri = Tri;
		Sample.Bary = Bary;
		Sample.Pos = Bary(0) * A + Bary(1) * B + Bary(2) * C;
		Sample.Area = SampleArea;
		Samples.push_back(Sample);
	}

	return Samples;
}
