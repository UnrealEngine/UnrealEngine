// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Cuts/Topology.h"
#include "JOULECore/Internal/JOULE/Voxel/LeafGraph.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <map>
#include <optional>
#include <queue>
#include <set>
#include <vector>

namespace JOULE
{
	inline constexpr double GOnFaceTol = 1e-5;

	struct FAxisPlane
	{
		/** Axis the plane is perpendicular to */
		int32 Axis  = -1;

		/** Integer layer along that axis */
		int32 Plane = 0;

		/** Lexicographic, matching the std::pair ordering this replaced (map/set iteration order) */
		friend bool operator<(const FAxisPlane& A, const FAxisPlane& B)
		{
			return A.Axis != B.Axis ? A.Axis < B.Axis : A.Plane < B.Plane;
		}

		/** Same axis and same layer */
		friend bool operator==(const FAxisPlane& A, const FAxisPlane& B)
		{
			return A.Axis == B.Axis && A.Plane == B.Plane;
		}
	};

	struct FDistNode
	{
		/** Distance to the node */
		double Dist = 0.0;

		/** Vertex id */
		int32 Node = -1;

		/** Distance first, node id as the tie-break */
		friend bool operator<(const FDistNode& A, const FDistNode& B)
		{
			return A.Dist != B.Dist ? A.Dist < B.Dist : A.Node < B.Node;
		}

		/** The mirror of operator<, so max-heaps pop in the old order too */
		friend bool operator>(const FDistNode& A, const FDistNode& B)
		{
			return A.Dist != B.Dist ? A.Dist > B.Dist : A.Node > B.Node;
		}
	};

	inline std::optional<FCutFace> LeafBoundaryFaceOfEdge(const MatX& Qf, int32 A, int32 B, int32 LatDepth, const FLeafGraph& G);

	struct FOnFaceEdgePredicate
	{
		/** Per-vertex FINE-lattice coordinates */
		const MatX* FineCoords = nullptr;

		/** Depth of that fine lattice */
		int32 LatticeDepth = 0;

		/** Leaf graph the two-distinct-leaves test consults */
		const FLeafGraph* LeafGraph = nullptr;

		/** True when the edge lies on a leaf-boundary face */
		bool IsOnFace(int32 VertA, int32 VertB) const
		{
			return static_cast<bool>(LeafBoundaryFaceOfEdge(*FineCoords, VertA, VertB, LatticeDepth, *LeafGraph));
		}
	};

	inline int32 ClampCellIndex(int32 Cell, int32 Res)
	{
		return std::max(0, std::min(Res - 1, Cell));
	}

	inline std::optional<FAxisPlane> OnFace(const MatX& Q, int32 A, int32 B, double Tol = GOnFaceTol)
	{
		std::optional<FAxisPlane> Best;
		double BestDeviation = 0.0;

		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const int64 RoundA = std::lround(Q(A, Axis));
			const int64 RoundB = std::lround(Q(B, Axis));
			if (RoundA == RoundB)
			{
				const double Deviation = std::max(std::abs(Q(A, Axis) - RoundA), std::abs(Q(B, Axis) - RoundB));
				if (Deviation < Tol && (!Best || Deviation < BestDeviation))
				{
					Best = FAxisPlane{Axis, static_cast<int32>(RoundA)};
					BestDeviation = Deviation;
				}
			}
		}

		return Best;
	}

	inline std::optional<FCutFace> LeafBoundaryFaceOfEdge(const MatX& Qf, int32 A, int32 B, int32 LatDepth,
	                                                      const FLeafGraph& G)
	{
		const std::optional<FAxisPlane> Carrier = OnFace(Qf, A, B);
		if (!Carrier || Carrier->Plane < 1)
		{
			// Outer lattice plane: no internal face.
			return std::nullopt;
		}

		const int32 CellsPerAxis = 1 << LatDepth;
		if (Carrier->Plane >= CellsPerAxis)
		{
			return std::nullopt;
		}

		const int32 Axis = Carrier->Axis;
		int32 Hi[3];

		for (int32 k = 0; k < 3; ++k)
		{
			Hi[k] = ClampCellIndex(static_cast<int32>(std::floor(0.5 * (Qf(A, k) + Qf(B, k)))), CellsPerAxis);
		}

		Hi[Axis] = Carrier->Plane;
		int32 Lo[3] = {Hi[0], Hi[1], Hi[2]};
		Lo[Axis] -= 1;

		const int32 LeafLo = G.LeafAtCell(Lo[0], Lo[1], Lo[2]);
		const int32 LeafHi = G.LeafAtCell(Hi[0], Hi[1], Hi[2]);
		if (LeafLo < 0 || LeafHi < 0 || LeafLo == LeafHi)
		{
			// No leaf boundary here; nothing for the weld to separate.
			return std::nullopt;
		}

		// Record at the FINER leaf's depth: that leaf owns the whole shared face, so its corners are the
		// ones the weld will split. Derive the depth from the leaf's own extent (LeafRange is in fine
		// cells).
		int32 LoA[3];
		int32 HiA[3];
		int32 LoB[3];
		int32 HiB[3];
		G.LeafRange(LeafLo, LoA, HiA);
		G.LeafRange(LeafHi, LoB, HiB);

		const int32 ExtentA = HiA[Axis] - LoA[Axis];
		const int32 ExtentB = HiB[Axis] - LoB[Axis];
		const bool bLoFiner = ExtentA <= ExtentB;
		const int32* Base = bLoFiner ? LoA : LoB;

		int32 Shift = 0;
		while ((1 << Shift) < (bLoFiner ? ExtentA : ExtentB))
		{
			++Shift;
		}

		FCutFace Face;
		Face.Depth = LatDepth - Shift;
		Face.Axis = Axis;
		for (int32 k = 0; k < 3; ++k)
		{
			Face.I[k] = Base[k] >> Shift;
		}

		if (bLoFiner)
		{
			// The lo-side leaf is the finer one, so its HI face is the contact.
			Face.I[Axis] += 1;
		}

		return Face;
	}

	inline std::vector<int32> DijkstraPath(const FMesh& Mesh, const std::vector<int32>& Sources,
	                                       const std::set<int32>& Targets,
	                                       const std::set<FUEdge>& Forbid,
	                                       const MatX* OnFaceQ = nullptr,
	                                       const FOnFaceEdgePredicate* OnFacePred = nullptr,
	                                       const std::set<int32>* BlockedVerts = nullptr,
	                                       const std::vector<double>* StepWeight = nullptr)
	{
		std::map<int32, double> Dist;
		std::map<int32, int32> Prev;
		std::set<int32> SourceSet(Sources.begin(), Sources.end());
		std::priority_queue<FDistNode, std::vector<FDistNode>, std::greater<FDistNode>> Queue;

		for (int32 Source : Sources)
		{
			Dist[Source] = 0.0;
			Queue.push({0.0, Source});
		}

		while (!Queue.empty())
		{
			const FDistNode Top = Queue.top();
			Queue.pop();
			const double D = Top.Dist;
			const int32 Vert = Top.Node;

			const auto Found = Dist.find(Vert);
			if (Found == Dist.end() || D > Found->second)
			{
				continue;
			}

			// Target reached: walk the predecessor chain back
			if (Targets.count(Vert) && !SourceSet.count(Vert))
			{
				std::vector<int32> Path{Vert};
				while (Prev.count(Path.back()))
				{
					Path.push_back(Prev[Path.back()]);
				}

				std::reverse(Path.begin(), Path.end());
				return Path;
			}

			for (int32 Neighbor : Mesh.VNeighbor[Vert])
			{
				if (BlockedVerts && BlockedVerts->count(Neighbor))
				{
					// Stepping INTO a cut vertex would cross the arc (blocked on expansion, so sources
					// stay usable).
					continue;
				}

				if (Forbid.count(MakeUEdge(Vert, Neighbor)))
				{
					continue;
				}

				if (OnFacePred)
				{
					// Leaf-boundary faces only.
					if (!OnFacePred->IsOnFace(Vert, Neighbor))
					{
						continue;
					}
				}
				else if (OnFaceQ && !OnFace(*OnFaceQ, Vert, Neighbor))
				{
					// Voxel-face edges only.
					continue;
				}

				// StepWeight (energy ridge routing): scale the rest-length cost so stepping toward a high-energy
				// (low-weight) vertex is cheap -> the path THREADS the distortion crest. null => plain length.
				const double Weight = (StepWeight && Neighbor < static_cast<int32>(StepWeight->size()))
				                          ? (*StepWeight)[Neighbor] : 1.0;
				const double NewDist = D + (Mesh.VRest.row(Vert) - Mesh.VRest.row(Neighbor)).norm() * Weight;

				const auto FoundNeighbor = Dist.find(Neighbor);
				if (FoundNeighbor == Dist.end() || NewDist < FoundNeighbor->second)
				{
					Dist[Neighbor] = NewDist;
					Prev[Neighbor] = Vert;
					Queue.push({NewDist, Neighbor});
				}
			}
		}

		return {};
	}
}
