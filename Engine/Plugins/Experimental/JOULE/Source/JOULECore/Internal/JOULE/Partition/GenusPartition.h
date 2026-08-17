// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULE/Core/JouleConfig.h"

#include <vector>

namespace JOULE
{
	bool MeshIsDiskWeak(const FMesh& Mesh);

	bool PartitionGenusSharedSpace(const FBuildContext& Ctx, FMesh& Mesh);

	std::vector<FMesh> PartitionGenusMeshSpace(const FBuildContext& Ctx, const FMesh& Mesh);

	/** Must be single component */
	std::vector<FMesh> PartitionGenus(const FBuildContext& Ctx, const FMesh& Mesh);
}
