// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Core/TriBVH.h"
#include "JOULECore/Internal/JOULE/Core/ClosestPoint.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <limits>

namespace JOULE
{
	void FTriBVH::Build(const MatX& InPts, const MatXi& InFaces)
	{
		Pts = &InPts;
		Faces = &InFaces;

		const int32 FaceCount = static_cast<int32>(InFaces.rows());
		Tris.resize(FaceCount);
		Centroids.resize(FaceCount);
		TriMin.resize(FaceCount);
		TriMax.resize(FaceCount);
		for (int32 Tri = 0; Tri < FaceCount; ++Tri)
		{
			Tris[Tri] = Tri;
			const Vec3 A = InPts.row(InFaces(Tri, 0)).transpose();
			const Vec3 B = InPts.row(InFaces(Tri, 1)).transpose();
			const Vec3 C = InPts.row(InFaces(Tri, 2)).transpose();
			Centroids[Tri] = (InPts.row(InFaces(Tri, 0)) + InPts.row(InFaces(Tri, 1))
			                  + InPts.row(InFaces(Tri, 2))).transpose() / 3.0;

			// Per-triangle box once; every node level above unions these instead of re-reading three rows
			TriMin[Tri] = A.cwiseMin(B).cwiseMin(C);
			TriMax[Tri] = A.cwiseMax(B).cwiseMax(C);
		}

		Nodes.clear();
		Nodes.reserve(std::max(1, FaceCount * 2));

		if (FaceCount > 0)
		{
			BuildNode(0, FaceCount);
		}

		TriMin.clear();
		TriMin.shrink_to_fit();
		TriMax.clear();
		TriMax.shrink_to_fit();
	}

	int32 FTriBVH::BuildNode(int32 Start, int32 Count)
	{
		const int32 NodeIndex = static_cast<int32>(Nodes.size());
		Nodes.push_back(FNode{});

		const double Big = std::numeric_limits<double>::max();
		Vec3 BoxMin(Big, Big, Big);
		Vec3 BoxMax(-Big, -Big, -Big);
		Vec3 CentroidMin(Big, Big, Big);
		Vec3 CentroidMax(-Big, -Big, -Big);
		for (int32 i = Start; i < Start + Count; ++i)
		{
			const int32 Tri = Tris[i];
			BoxMin = BoxMin.cwiseMin(TriMin[Tri]);
			BoxMax = BoxMax.cwiseMax(TriMax[Tri]);
			CentroidMin = CentroidMin.cwiseMin(Centroids[Tri]);
			CentroidMax = CentroidMax.cwiseMax(Centroids[Tri]);
		}

		FNode Node;
		Node.BoxMin = BoxMin;
		Node.BoxMax = BoxMax;
		Node.Start = Start;
		Node.Count = Count;

		if (Count > GBvhLeafFaces)
		{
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

	double FTriBVH::AabbDistSq(const Vec3& P, const Vec3& Min, const Vec3& Max)
	{
		double DistSq = 0.0;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const double Delta = P[Axis] < Min[Axis] ? Min[Axis] - P[Axis] : (P[Axis] > Max[Axis] ? P[Axis] - Max[Axis] : 0.0);
			DistSq += Delta * Delta;
		}

		return DistSq;
	}

	double FTriBVH::AabbAabbDistSq(const Vec3& AMin, const Vec3& AMax, const Vec3& BMin, const Vec3& BMax)
	{
		double DistSq = 0.0;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const double Delta = std::max(0.0, std::max(BMin[Axis] - AMax[Axis], AMin[Axis] - BMax[Axis]));
			DistSq += Delta * Delta;
		}

		return DistSq;
	}

	bool FTriBVH::Closest(const Vec3& P, int32& OutFace, Vec3& OutBary, double& OutDistSq) const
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

	bool FTriBVH::BoxWithin(const Vec3& Min, const Vec3& Max, double Limit) const
	{
		if (Nodes.empty())
		{
			return false;
		}

		// Any point of the box within the limit of any face: nodes farther than the limit from the box are
		// skipped, the first face within it answers
		const double LimitSq = Limit * Limit;
		int32 Stack[GBvhStackMax];
		int32 StackTop = 0;
		Stack[StackTop++] = 0;

		while (StackTop > 0)
		{
			--StackTop;
			const FNode& Node = Nodes[Stack[StackTop]];
			if (AabbAabbDistSq(Min, Max, Node.BoxMin, Node.BoxMax) > LimitSq)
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
					if (TriangleBoxDistance2(Min, Max, A, B, C) <= LimitSq)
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
}
