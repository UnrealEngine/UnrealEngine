// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Curve/GeneralPolygon2.h"
#include "Geometry/DoodleGeo.h"

namespace UE::Doodle
{

/** Returns about how many triangles AddPolygonsGeometry adds for the given number of vertices. */
int32 GetTriangulationTriangleCount(int32 InVertexCount);

/** Adds triangles that fill the given polygons where they wind non zero. */
void AddPolygonsGeometry(const FGeometryBuilder& InBuilder, TConstArrayView<Geometry::FGeneralPolygon2d> InPolygons, EVertexGroup InGroup, int32 InPrimitiveIndex, const TCHAR* InDebugName);

} // UE::Doodle
