// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <array>

namespace JOULE
{
	struct FMesh;

	double Cross2(const std::array<double, 2>& O, const std::array<double, 2>& A, const std::array<double, 2>& B);

	double UvMinObbArea(const FMesh& Mesh);

	double ChartEmptyFrac(const FMesh& Mesh);
}
