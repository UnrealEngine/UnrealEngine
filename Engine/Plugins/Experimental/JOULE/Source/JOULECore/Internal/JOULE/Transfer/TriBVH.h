// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/ClosestPoint.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <limits>
#include <vector>

namespace JOULE
{
	inline constexpr int32 GBvhStackMax = 128;
	inline constexpr int32 GBvhLeafFaces = 4;
	inline constexpr double GBvhSplitEps = 1e-30;

	struct FCentroidLess
	{
		const std::vector<Vec3>& Centroids;
		int32 Axis;

		bool operator()(int32 A, int32 B) const
		{
			return Centroids[A][Axis] < Centroids[B][Axis];
		}
	};

	struct FTriBVH
	{
		void Build(const MatX& InPts, const MatXi& InFaces)
		{
			Pts = &InPts;
			Faces = &InFaces;

			const int32 FaceCount = static_cast<int32>(InFaces.rows());
			Tris.resize(FaceCount);
			Centroids.resize(FaceCount);
			for (int32 Tri = 0; Tri < FaceCount; ++Tri)
			{
				Tris[Tri] = Tri;
				Centroids[Tri] = (InPts.row(InFaces(Tri, 0)) + InPts.row(InFaces(Tri, 1))
				                  + InPts.row(InFaces(Tri, 2))).transpose() / 3.0;
			}

			Nodes.clear();
			Nodes.reserve(std::max(1, FaceCount * 2));

			if (FaceCount > 0)
			{
				BuildNode(0, FaceCount);
			}
		}

		int32 BuildNode(int32 Start, int32 Count)
		{
			const int32 NodeIndex = static_cast<int32>(Nodes.size());
			Nodes.push_back(FNode{});

			const double Big = std::numeric_limits<double>::max();
			Vec3 BoxMin(Big, Big, Big);
			Vec3 BoxMax(-Big, -Big, -Big);
			for (int32 i = Start; i < Start + Count; ++i)
			{
				const int32 Tri = Tris[i];
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const Vec3 P = Pts->row((*Faces)(Tri, Corner)).transpose();
					BoxMin = BoxMin.cwiseMin(P);
					BoxMax = BoxMax.cwiseMax(P);
				}
			}

			FNode Node;
			Node.BoxMin = BoxMin;
			Node.BoxMax = BoxMax;
			Node.Start = Start;
			Node.Count = Count;

			if (Count > GBvhLeafFaces)
			{
				Vec3 CentroidMin(Big, Big, Big);
				Vec3 CentroidMax(-Big, -Big, -Big);
				for (int32 i = Start; i < Start + Count; ++i)
				{
					CentroidMin = CentroidMin.cwiseMin(Centroids[Tris[i]]);
					CentroidMax = CentroidMax.cwiseMax(Centroids[Tris[i]]);
				}

				const Vec3 Extent = CentroidMax - CentroidMin;
				const int32 Axis = (Extent[0] >= Extent[1] && Extent[0] >= Extent[2]) ? 0 : (Extent[1] >= Extent[2] ? 1 : 2);

				if (Extent[Axis] > GBvhSplitEps)
				{
					const int32 Mid = Start + Count / 2;
					std::nth_element(Tris.begin() + Start, Tris.begin() + Mid, Tris.begin() + Start + Count,
					                 FCentroidLess{Centroids, Axis});

					const int32 Left = BuildNode(Start, Mid - Start);
					const int32 Right = BuildNode(Mid, Start + Count - Mid);

					// Internal node
					Node.Left = Left;
					Node.Right = Right;
					Node.Count = 0;
				}
			}

			Nodes[NodeIndex] = Node;

			return NodeIndex;
		}

		static double AabbDistSq(const Vec3& P, const Vec3& Min, const Vec3& Max)
		{
			double DistSq = 0.0;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				const double Delta = P[Axis] < Min[Axis] ? Min[Axis] - P[Axis] : (P[Axis] > Max[Axis] ? P[Axis] - Max[Axis] : 0.0);
				DistSq += Delta * Delta;
			}

			return DistSq;
		}

		bool Closest(const Vec3& P, int32& OutFace, Vec3& OutBary, double& OutDistSq) const
		{
			if (Nodes.empty())
			{
				return false;
			}

			double BestDistSq = std::numeric_limits<double>::max();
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
					Stack[StackTop++] = Node.Left;
					Stack[StackTop++] = Node.Right;
				}
			}

			OutFace = BestFace;
			OutBary = BestBary;
			OutDistSq = BestDistSq;

			return BestFace >= 0;
		}

		bool AnyWithin(const Vec3& P, double BoundSq) const
		{
			if (Nodes.empty())
			{
				return false;
			}

			int32 Stack[GBvhStackMax];
			int32 StackTop = 0;
			Stack[StackTop++] = 0;

			while (StackTop > 0)
			{
				--StackTop;
				const FNode& Node = Nodes[Stack[StackTop]];
				if (AabbDistSq(P, Node.BoxMin, Node.BoxMax) > BoundSq)
				{
					continue;
				}

				if (Node.Count > 0)
				{
					for (int32 i = Node.Start; i < Node.Start + Node.Count; ++i)
					{
						const int32 Tri = Tris[i];
						const Vec3 A = Pts->row((*Faces)(Tri, 0)).transpose();
						const Vec3 B = Pts->row((*Faces)(Tri, 1)).transpose();
						const Vec3 C = Pts->row((*Faces)(Tri, 2)).transpose();

						Vec3 Foot;
						Vec3 Bary;
						ClosestOnTriangle(P, A, B, C, Foot, Bary);

						if ((P - Foot).squaredNorm() <= BoundSq)
						{
							return true;
						}
					}
				}
				else if (StackTop + 2 <= GBvhStackMax)
				{
					Stack[StackTop++] = Node.Left;
					Stack[StackTop++] = Node.Right;
				}
			}

			return false;
		}
		
		struct FNode
		{
			Vec3 BoxMin;
			Vec3 BoxMax;
			int32 Left  = -1;
			int32 Right = -1;
			int32 Start = 0;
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
	};
}
