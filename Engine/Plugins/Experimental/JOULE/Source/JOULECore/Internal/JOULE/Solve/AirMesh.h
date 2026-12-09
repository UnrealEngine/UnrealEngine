// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "HAL/Platform.h"

#include <optional>
#include <vector>

namespace JOULE
{
	struct FBuildContext;

	struct FAirMesh
	{
		/** Throwaway barrier mesh (rest == build-time UV) */
		FMesh Air;

		/** Air vertex -> combined-system global id */
		VecXi LocalToGlobal;

		/** Air-local ids of the fixed outer box ring */
		std::vector<int32> BoxLocal;
	};

	std::optional<FAirMesh> BuildAirMesh(const FBuildContext& Ctx, const FMesh& Mesh);

	bool AirInjective(const FMesh& Air);
}
