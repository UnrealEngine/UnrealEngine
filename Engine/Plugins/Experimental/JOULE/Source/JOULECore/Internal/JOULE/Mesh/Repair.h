// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

namespace JOULE
{
	class FFieldTopology;
	struct FMesh;

	/** Split over-merged vertices into one per face fan; duplicates inherit the source vertex's override. Returns the duplicates added */
	int32 MakeManifold(FMesh& Mesh, FFieldTopology& Topology);

	/** Log pinch vertices, non-manifold edges and ill-conditioned triangles; returns the pinch count */
	int32 ValidatePinches(const FMesh& Mesh, const char* Stage);
}
