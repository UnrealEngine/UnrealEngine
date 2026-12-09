// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Topology/OOB.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Topology/Area.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace JOULE
{
	double Cross2(const std::array<double, 2>& O, const std::array<double, 2>& A, const std::array<double, 2>& B)
	{
		return (A[0] - O[0]) * (B[1] - O[1]) - (A[1] - O[1]) * (B[0] - O[0]);
	}

	double UvMinObbArea(const FMesh& Mesh)
	{
		// Collect the referenced UV verts once each
		std::vector<char> Seen(Mesh.V.rows(), 0);
		std::vector<std::array<double, 2>> Points;

		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 Vert = Mesh.F(Tri, Corner);
				if (!Seen[Vert])
				{
					Seen[Vert] = 1;
					Points.push_back({Mesh.V(Vert, 0), Mesh.V(Vert, 1)});
				}
			}
		}

		const int32 PointCount = static_cast<int32>(Points.size());
		if (PointCount < 3)
		{
			return 0.0;
		}

		std::sort(Points.begin(), Points.end());

		// Monotone-chain hull: lower then upper
		std::vector<std::array<double, 2>> Hull(2 * PointCount);
		int32 HullSize = 0;
		for (int32 i = 0; i < PointCount; ++i)
		{
			while (HullSize >= 2 && Cross2(Hull[HullSize - 2], Hull[HullSize - 1], Points[i]) <= 0)
			{
				--HullSize;
			}

			Hull[HullSize++] = Points[i];
		}

		for (int32 i = PointCount - 2, Lower = HullSize + 1; i >= 0; --i)
		{
			while (HullSize >= Lower && Cross2(Hull[HullSize - 2], Hull[HullSize - 1], Points[i]) <= 0)
			{
				--HullSize;
			}

			Hull[HullSize++] = Points[i];
		}

		// Hull vertex count (Hull[HullVerts] == Hull[0])
		const int32 HullVerts = HullSize - 1;

		if (HullVerts < 3)
		{
			return 0.0;
		}

		// Rotate to each hull edge, keep the smallest axis-aligned box
		double Best = std::numeric_limits<double>::infinity();
		for (int32 i = 0; i < HullVerts; ++i)
		{
			double EdgeX = Hull[i + 1][0] - Hull[i][0];
			double EdgeY = Hull[i + 1][1] - Hull[i][1];
			const double Len = std::hypot(EdgeX, EdgeY);
			if (Len < 1e-30)
			{
				continue;
			}
			EdgeX /= Len;
			EdgeY /= Len;

			double MinU = 1e300;
			double MaxU = -1e300;
			double MinV = 1e300;
			double MaxV = -1e300;

			for (int32 j = 0; j < HullVerts; ++j)
			{
				const double U = Hull[j][0] * EdgeX + Hull[j][1] * EdgeY;
				const double V = -Hull[j][0] * EdgeY + Hull[j][1] * EdgeX;

				MinU = std::min(MinU, U);
				MaxU = std::max(MaxU, U);
				MinV = std::min(MinV, V);
				MaxV = std::max(MaxV, V);
			}

			Best = std::min(Best, (MaxU - MinU) * (MaxV - MinV));
		}

		return std::isfinite(Best) ? Best : 0.0;
	}

	double ChartEmptyFrac(const FMesh& Mesh)
	{
		const double Obb = UvMinObbArea(Mesh);
		if (Obb <= 1e-30)
		{
			return 0.0;
		}

		return std::clamp(1.0 - UvUsedArea(Mesh) / Obb, 0.0, 1.0);
	}
}
