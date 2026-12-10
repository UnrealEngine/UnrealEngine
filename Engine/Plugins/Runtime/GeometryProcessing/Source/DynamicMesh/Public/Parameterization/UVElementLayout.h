// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "IndexTypes.h"
#include "VectorTypes.h"

namespace UE::Geometry
{
/**
 * UV layout as elements on triangle corners, independent of the mesh type that holds the triangles.
 * A triangle's elements must all be in one island. Seam vertices have more than one element.
 */
struct FUVElementLayout
{
	/** Elements of each triangle's corners */
	TArray<FIndex3i> TriangleElements;

	/** UV of each element */
	TArray<FVector2f> ElementUVs;

	/** Mesh vertex of each element */
	TArray<int32> ElementVertices;

	/** Island of each element, in [0, NumIslands) */
	TArray<int32> ElementIslands;

	int32 NumIslands = 0;
};
} // namespace UE::Geometry
