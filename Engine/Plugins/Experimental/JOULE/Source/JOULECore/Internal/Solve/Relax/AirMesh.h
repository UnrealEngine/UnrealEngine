// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/Core/Mesh.h"
#include "JOULECore/Public/Core/JouleConfig.h"
#include "HAL/Platform.h"

#include <optional>
#include <vector>

namespace JOULE
{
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
