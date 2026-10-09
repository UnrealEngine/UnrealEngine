// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"

#include "HAL/Platform.h"

#include <algorithm>
#include <cmath>

namespace JOULE
{
	static constexpr double GWellShapedAreaRel = 1e-3;
	
	inline double SignedUvArea(const FMesh& Mesh, int32 Tri)
	{
		const Eigen::Vector2d A = Mesh.V.row(Mesh.F(Tri, 0));
		const Eigen::Vector2d B = Mesh.V.row(Mesh.F(Tri, 1));
		const Eigen::Vector2d C = Mesh.V.row(Mesh.F(Tri, 2));
		return (B.x() - A.x()) * (C.y() - A.y()) - (B.y() - A.y()) * (C.x() - A.x());
	}

	inline double RestArea(const FMesh& Mesh)
	{
		double Area = 0.0;

		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			const Vec3 A = Mesh.VRest.row(Mesh.F(Tri, 0)).transpose();
			const Vec3 B = Mesh.VRest.row(Mesh.F(Tri, 1)).transpose();
			const Vec3 C = Mesh.VRest.row(Mesh.F(Tri, 2)).transpose();
			Area += JOULE::Geometry::TriArea3(A, B, C);
		}

		return Area;
	}

	inline double RestBboxDiag(const FMesh& Mesh)
	{
		if (Mesh.NumVerts() == 0)
		{
			return 1.0;
		}

		const Eigen::RowVector3d Lo = Mesh.VRest.colwise().minCoeff();
		const Eigen::RowVector3d Hi = Mesh.VRest.colwise().maxCoeff();

		return std::max((Hi - Lo).norm(), 1e-12);
	}

	inline double UvUsedArea(const FMesh& Mesh)
	{
		double Area = 0.0;

		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			const auto P0 = Mesh.V.row(Mesh.F(Tri, 0));
			const auto P1 = Mesh.V.row(Mesh.F(Tri, 1));
			const auto P2 = Mesh.V.row(Mesh.F(Tri, 2));
			Area += 0.5 * std::abs((P1(0) - P0(0)) * (P2(1) - P0(1)) - (P1(1) - P0(1)) * (P2(0) - P0(0)));
		}

		return Area;
	}
}
