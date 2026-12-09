// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <array>
#include <vector>

namespace JOULE
{
	class FFieldTopology;
	struct FLatticeFrame;
	struct FMesh;

	/** Grow the recorded cut faces along the surface until the cut clears it; OutTurnCells gets the cells where it turned */
	void GrowCutCollar(const FMesh& Mesh, const Vec3& PMin, double RootWidth, FCutSet& InOutCuts, std::vector<std::array<int32, 4>>* OutTurnCells);

	/** The faces the collar adds beyond the recorded cuts, for the viewer */
	std::vector<FCutFace> GrownCollarFaces(const FMesh& Mesh, const FFieldTopology& Topology, const FLatticeFrame& Frame);
}
