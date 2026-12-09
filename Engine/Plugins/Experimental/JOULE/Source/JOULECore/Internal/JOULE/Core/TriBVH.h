// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/ClosestPoint.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <limits>
#include <vector>

namespace JOULE
{
	inline constexpr int32 GBvhStackMax = 128;
	inline constexpr int32 GBvhLeafFaces = 4;
	inline constexpr double GBvhSplitEps = 1e-30;

	struct FCentroidLess
	{
		bool operator()(int32 A, int32 B) const
		{
			return Centroids[A][Axis] < Centroids[B][Axis];
		}

		/** Per-face centroid */
		const std::vector<Vec3>& Centroids;

		/** Split axis */
		int32 Axis;
	};

	struct FTriBVH
	{
		void Build(const MatX& InPts, const MatXi& InFaces);

		int32 BuildNode(int32 Start, int32 Count);

		static double AabbDistSq(const Vec3& P, const Vec3& Min, const Vec3& Max);

		static double AabbAabbDistSq(const Vec3& AMin, const Vec3& AMax, const Vec3& BMin, const Vec3& BMax);

		bool Closest(const Vec3& P, int32& OutFace, Vec3& OutBary, double& OutDistSq) const;

		template <typename FAccept>
		bool ClosestWhere(const Vec3& P, const FAccept& Accept, int32& OutFace, Vec3& OutBary, double& OutDistSq,
		                  double MaxDistSq = std::numeric_limits<double>::max()) const
		{
			if (Nodes.empty())
			{
				return false;
			}

			double BestDistSq = MaxDistSq;
			int32 BestFace = -1;
			Vec3 BestBary(0, 0, 0);

			int32 Stack[GBvhStackMax];
			int32 StackTop = 0;
			Stack[StackTop++] = 0;

			while (StackTop > 0)
			{
				--StackTop;
				const FNode& Node = Nodes[Stack[StackTop]];
				if (AabbDistSq(P, Node.BoxMin, Node.BoxMax) >= BestDistSq)
				{
					continue;
				}

				if (Node.Count > 0)
				{
					for (int32 i = Node.Start; i < Node.Start + Node.Count; ++i)
					{
						const int32 Tri = Tris[i];
						if (!Accept(Tri))
						{
							continue;
						}

						const Vec3 A = Pts->row((*Faces)(Tri, 0)).transpose();
						const Vec3 B = Pts->row((*Faces)(Tri, 1)).transpose();
						const Vec3 C = Pts->row((*Faces)(Tri, 2)).transpose();

						Vec3 Foot;
						Vec3 Bary;
						ClosestOnTriangle(P, A, B, C, Foot, Bary);
						const double DistSq = (P - Foot).squaredNorm();

						if (DistSq < BestDistSq)
						{
							BestDistSq = DistSq;
							BestFace = Tri;
							BestBary = Bary;
						}
					}
				}
				else if (StackTop + 2 <= GBvhStackMax)
				{
					// Farther child below, nearer child on top
					const double LeftDistSq = AabbDistSq(P, Nodes[Node.Left].BoxMin, Nodes[Node.Left].BoxMax);
					const double RightDistSq = AabbDistSq(P, Nodes[Node.Right].BoxMin, Nodes[Node.Right].BoxMax);
					if (LeftDistSq <= RightDistSq)
					{
						Stack[StackTop++] = Node.Right;
						Stack[StackTop++] = Node.Left;
					}
					else
					{
						Stack[StackTop++] = Node.Left;
						Stack[StackTop++] = Node.Right;
					}
				}
			}

			OutFace = BestFace;
			OutBary = BestBary;
			OutDistSq = BestDistSq;

			return BestFace >= 0;
		}

		bool ClosestNear(const Vec3& P, int32& OutFace, Vec3& OutBary, double& OutDistSq) const
		{
			return ClosestWhere(P, [](int32) { return true; }, OutFace, OutBary, OutDistSq);
		}

		bool BoxWithin(const Vec3& Min, const Vec3& Max, double Limit) const;

		struct FNode
		{
			/** Box lower corner */
			Vec3 BoxMin;

			/** Box upper corner */
			Vec3 BoxMax;

			/** Left child, -1 on a leaf */
			int32 Left  = -1;

			/** Right child, -1 on a leaf */
			int32 Right = -1;

			/** First face in Tris */
			int32 Start = 0;

			/** Faces in the leaf, 0 on an internal node */
			int32 Count = 0;
		};

		/** Soup vertex positions, borrowed from the caller */
		const MatX*  Pts   = nullptr;

		/** Soup index rows, borrowed from the caller */
		const MatXi* Faces = nullptr;

		/** The flattened tree; node 0 is the root */
		std::vector<FNode> Nodes;

		/** Face indices, reordered during build */
		std::vector<int32> Tris;

		/** Per-face centroid */
		std::vector<Vec3> Centroids;

		/** Per-triangle box minima, alive only during Build */
		std::vector<Vec3> TriMin;

		/** Per-triangle box maxima, alive only during Build */
		std::vector<Vec3> TriMax;
	};
}
