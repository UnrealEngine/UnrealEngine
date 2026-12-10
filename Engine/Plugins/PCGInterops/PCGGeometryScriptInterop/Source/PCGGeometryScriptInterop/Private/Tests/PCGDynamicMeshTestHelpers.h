// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "CoreTypes.h"
#include "Math/Box.h"

class UPCGDynamicMeshData;

namespace PCGTestsCommon
{
	struct FTestData;
}

namespace PCGDynamicMeshTestHelpers
{
	/** A closed 100cm box resting on the origin, with one PolyGroup per side and every edge subdivided by Steps vertices. */
	UPCGDynamicMeshData* MakeBox(int32 Steps = 0);

	/** Runs the node on a single mesh and returns the mesh it outputs, or null if it did not output exactly one mesh. */
	const UPCGDynamicMeshData* Run(PCGTestsCommon::FTestData& TestData, UPCGDynamicMeshData* Input);

	int32 GetNumTriangles(const UPCGDynamicMeshData* Data);

	FBox GetBounds(const UPCGDynamicMeshData* Data);
}

#endif // WITH_EDITOR
