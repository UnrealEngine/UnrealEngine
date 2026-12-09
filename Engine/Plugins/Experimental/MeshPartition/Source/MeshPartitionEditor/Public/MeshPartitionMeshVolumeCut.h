// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Operations/MeshConvexVolumeCut.h"
#include "PlaneTypes.h"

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

/**
 * Cut the mesh with a convex volume defined by a set of planes, keeping the geometry on one side, and clipping/deleting the rest.
 *
 * @param InOutMesh The mesh to cut, modified in place
 * @param InPlanes The cutting planes, in the mesh's coordinate space; normals point outward from the kept volume
 * @param InSide Which side of the volume surface to keep
 * @return false if the cut could not run (e.g. no planes); the mesh is unmodified in that case
 */
MESHPARTITIONEDITOR_API bool CutMeshDataWithPlanes(FMeshData& InOutMesh, TConstArrayView<Geometry::FPlane3d> InPlanes, Geometry::EMeshConvexVolumeCutSide InSide);

} // namespace UE::MeshPartition
