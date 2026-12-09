// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "HAL/Platform.h"

namespace JOULE
{

	inline double SignedUvArea(const FMesh& Mesh, int32 Tri)
	{
		const Eigen::Vector2d A = Mesh.V.row(Mesh.F(Tri, 0));
		const Eigen::Vector2d B = Mesh.V.row(Mesh.F(Tri, 1));
		const Eigen::Vector2d C = Mesh.V.row(Mesh.F(Tri, 2));
		return (B.x() - A.x()) * (C.y() - A.y()) - (B.y() - A.y()) * (C.x() - A.x());
	}

	double RestArea(const FMesh& Mesh);

	double RestBboxDiag(const FMesh& Mesh);

	double UvUsedArea(const FMesh& Mesh);
}
