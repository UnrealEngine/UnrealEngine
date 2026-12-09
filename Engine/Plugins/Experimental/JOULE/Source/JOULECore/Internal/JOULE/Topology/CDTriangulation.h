// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace JOULE
{
	using FPoint = std::array<double, 2>;

	inline constexpr double GInCircleTol = 1e-18;
	inline constexpr double GLocateOrientTol = 1e-14;
	inline constexpr int32 GLocateMaxSteps = 100000;

	inline int64 EdgeKey(int32 U, int32 V)
	{
		return static_cast<int64>(PackDirectedEdge(U, V));
	}

	inline int64 UndirEdgeKey(int32 U, int32 V)
	{
		return U < V ? EdgeKey(U, V) : EdgeKey(V, U);
	}

	struct FCdtMesh
	{
		void AddTri(int32 A, int32 B, int32 C)
		{
			Apex[EdgeKey(A, B)] = C;
			Apex[EdgeKey(B, C)] = A;
			Apex[EdgeKey(C, A)] = B;
		}

		void RemoveTri(int32 A, int32 B, int32 C)
		{
			Apex.erase(EdgeKey(A, B));
			Apex.erase(EdgeKey(B, C));
			Apex.erase(EdgeKey(C, A));
		}

		int32 ApexOf(int32 U, int32 V) const
		{
			const auto Found = Apex.find(EdgeKey(U, V));
			return Found == Apex.end() ? -1 : Found->second;
		}

		bool IsConstrained(int32 U, int32 V) const
		{
			return Constrained.count(UndirEdgeKey(U, V)) > 0;
		}

		bool InCircle(int32 A, int32 B, int32 C, int32 D) const
		{
			const double Ax = Verts[A][0] - Verts[D][0];
			const double Ay = Verts[A][1] - Verts[D][1];
			const double Bx = Verts[B][0] - Verts[D][0];
			const double By = Verts[B][1] - Verts[D][1];
			const double Cx = Verts[C][0] - Verts[D][0];
			const double Cy = Verts[C][1] - Verts[D][1];

			return ((Ax * Ax + Ay * Ay) * (Bx * Cy - Cx * By)
			      - (Bx * Bx + By * By) * (Ax * Cy - Cx * Ay)
			      + (Cx * Cx + Cy * Cy) * (Ax * By - Bx * Ay)) > GInCircleTol;
		}

		void Legalize(std::vector<FEdge>& Stack)
		{
			while (!Stack.empty())
			{
				const int32 U = Stack.back().U;
				const int32 V = Stack.back().V;
				Stack.pop_back();

				if (IsConstrained(U, V))
				{
					continue;
				}

				const int32 W1 = ApexOf(U, V);
				const int32 W2 = ApexOf(V, U);
				if (W1 < 0 || W2 < 0)
				{
					continue;
				}

				if (InCircle(U, V, W1, W2))
				{
					RemoveTri(U, V, W1);
					RemoveTri(V, U, W2);
					AddTri(W1, U, W2);
					AddTri(W1, W2, V);

					Stack.push_back({U, W2});
					Stack.push_back({W2, V});
					Stack.push_back({V, W1});
					Stack.push_back({W1, U});
				}
			}
		}

		double Orient(int32 A, int32 B, double Px, double Py) const
		{
			return (Verts[B][0] - Verts[A][0]) * (Py - Verts[A][1]) - (Verts[B][1] - Verts[A][1]) * (Px - Verts[A][0]);
		}

		std::array<int32, 3> Locate(double Px, double Py, int32 A, int32 B, int32 C) const
		{
			for (int32 Iteration = 0; Iteration < GLocateMaxSteps; ++Iteration)
			{
				if (Orient(A, B, Px, Py) < -GLocateOrientTol)
				{
					if (IsConstrained(A, B))
					{
						return {-1, -1, -1};
					}

					const int32 W = ApexOf(B, A);
					if (W < 0)
					{
						return {-1, -1, -1};
					}

					const int32 OldA = A;
					A = B;
					B = OldA;
					C = W;
					continue;
				}

				if (Orient(B, C, Px, Py) < -GLocateOrientTol)
				{
					if (IsConstrained(B, C))
					{
						return {-1, -1, -1};
					}

					const int32 W = ApexOf(C, B);
					if (W < 0)
					{
						return {-1, -1, -1};
					}

					A = C;
					C = W;
					continue;
				}

				if (Orient(C, A, Px, Py) < -GLocateOrientTol)
				{
					if (IsConstrained(C, A))
					{
						return {-1, -1, -1};
					}

					const int32 W = ApexOf(A, C);
					if (W < 0)
					{
						return {-1, -1, -1};
					}

					B = C;
					C = W;
					continue;
				}

				return {A, B, C};
			}

			return {-1, -1, -1};
		}

		bool Circumcenter(int32 A, int32 B, int32 C, double& OutX, double& OutY) const
		{
			const double Ax = Verts[A][0];
			const double Ay = Verts[A][1];
			const double Bx = Verts[B][0];
			const double By = Verts[B][1];
			const double Cx = Verts[C][0];
			const double Cy = Verts[C][1];

			const double Den = 2.0 * (Ax * (By - Cy) + Bx * (Cy - Ay) + Cx * (Ay - By));
			if (std::abs(Den) < Geometry::GTinyDenom)
			{
				return false;
			}

			const double A2 = Ax * Ax + Ay * Ay;
			const double B2 = Bx * Bx + By * By;
			const double C2 = Cx * Cx + Cy * Cy;

			OutX = (A2 * (By - Cy) + B2 * (Cy - Ay) + C2 * (Ay - By)) / Den;
			OutY = (A2 * (Cx - Bx) + B2 * (Ax - Cx) + C2 * (Bx - Ax)) / Den;

			return true;
		}

		std::vector<std::array<int32, 3>> UniqueTris() const
		{
			std::set<std::array<int32, 3>> Set;

			for (const auto& [Edge, ApexVert] : Apex)
			{
				const int32 U = static_cast<int32>(Edge >> 32);
				const int32 V = static_cast<int32>(static_cast<uint32>(Edge));
				const int32 W = ApexVert;

				// Rotate so the lowest vertex leads
				std::array<int32, 3> Tri;
				if (U < V && U < W)
				{
					Tri = {U, V, W};
				}
				else if (V < U && V < W)
				{
					Tri = {V, W, U};
				}
				else
				{
					Tri = {W, U, V};
				}

				Set.insert(Tri);
			}

			return std::vector<std::array<int32, 3>>(Set.begin(), Set.end());
		}

		double Dist(int32 I, int32 J) const
		{
			const double Dx = Verts[I][0] - Verts[J][0];
			const double Dy = Verts[I][1] - Verts[J][1];
			return std::sqrt(Dx * Dx + Dy * Dy);
		}

		double MinAngle(int32 A, int32 B, int32 C) const
		{
			const double SideA = Dist(B, C);
			const double SideB = Dist(C, A);
			const double SideC = Dist(A, B);

			const double AngleA = std::acos(std::clamp((SideB * SideB + SideC * SideC - SideA * SideA) / (2 * SideB * SideC + Geometry::GTinyDenom), -1.0, 1.0));
			const double AngleB = std::acos(std::clamp((SideA * SideA + SideC * SideC - SideB * SideB) / (2 * SideA * SideC + Geometry::GTinyDenom), -1.0, 1.0));
			const double AngleC = std::acos(std::clamp((SideA * SideA + SideB * SideB - SideC * SideC) / (2 * SideA * SideB + Geometry::GTinyDenom), -1.0, 1.0));

			return std::min({AngleA, AngleB, AngleC});
		}
		
		/** Vertex positions (owned by the caller) */
		std::vector<FPoint>& Verts;

		/** Undirected keys of the edges no flip may touch */
		const std::unordered_set<int64>& Constrained;

		/** Directed edge -> the apex of the triangle on its left */
		std::unordered_map<int64, int32> Apex;
	};
}
