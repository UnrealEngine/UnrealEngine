// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Voxel/JouleField.h"
#include "HAL/Platform.h"

namespace JOULE
{
	FJouleCache& GetCache(FMesh& Mesh);

	void EnsureFieldStateful(FMesh& Mesh, FJouleCache& Cache);

	int32 GridRes(FMesh& Mesh);

	double GridScale(FMesh& Mesh);

	Vec3 GridPMin(FMesh& Mesh);

	const MatXi& SampleVc(FMesh& Mesh);

	const MatXi& LeafCoords(FMesh& Mesh);

	const VecXi& LeafDepths(FMesh& Mesh);

	int32 LatticeDepth(FMesh& Mesh);
}
