// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Operations/MeshConvexVolumeCut.h"

namespace UE::MeshPartition
{

class FMeshData;

/**
 * Cut the mesh with an oriented box, keeping the geometry on one side of the box surface, and clipping/deleting the rest.
 *
 * @param InOutMesh The mesh to cut, modified in place
 * @param InBounds The cut box, in the mesh's coordinate space
 * @param InSide Which side of the box surface to keep
 * @return false if the cut could not run (e.g. invalid box); the mesh is unmodified in that case
 */
MESHPARTITIONEDITOR_API bool CutMeshDataWithOrientedBox(FMeshData& InOutMesh, const Geometry::FOrientedBox3d& InBounds, Geometry::EMeshConvexVolumeCutSide InSide);

} // namespace UE::MeshPartition
