// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Lattice/FieldLattice.h"
#include "HAL/Platform.h"

#include <memory>

namespace JOULE
{
	struct FBuildContext;
	class FFieldTopology;
	struct FLatticeCarry;
	struct FLatticeFrame;
	struct FMesh;

	/** The lattice key a build under these settings produces */
	FLatticeKey LatticeKeyOf(const FBuildContext& Ctx, int32 Res, const FFieldTopology& Topology);

	/**
	 * Build the octree skeleton of the mesh in the given frame. The carry is both input and output: a carried tree
	 * built under the same stamp is reused verbatim, one built in the same frame gives depth floors, and the tree
	 * built here is written back with its stamp.
	 */
	std::shared_ptr<const FFieldLattice> BuildFieldLattice(const FBuildContext& Ctx, const FMesh& Mesh, const FFieldTopology& Topology,
	                                                       const FLatticeFrame& Frame, FLatticeCarry& InOutCarry);
}
