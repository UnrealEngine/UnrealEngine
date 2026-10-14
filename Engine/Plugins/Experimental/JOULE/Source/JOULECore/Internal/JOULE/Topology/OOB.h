// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <array>

namespace JOULE
{
	struct FMesh;

	double Cross2(const std::array<double, 2>& O, const std::array<double, 2>& A, const std::array<double, 2>& B);

	double UvMinObbArea(const FMesh& Mesh);

	double ChartEmptyFrac(const FMesh& Mesh);
}
