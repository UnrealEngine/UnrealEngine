// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Field/AdaptiveGrid.h"
#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Lattice/CutCollar.h"
#include "JOULECore/Internal/JOULE/Lattice/FieldLattice.h"
#include "JOULECore/Internal/JOULE/Lattice/FieldSamples.h"
#include "JOULECore/Internal/JOULE/Lattice/LatticeCore.h"
#include "JOULECore/Internal/JOULE/Lattice/LeafQuadrature.h"
#include "JOULECore/Internal/JOULE/Lattice/Prolongation.h"
#include "JOULECore/Internal/JOULE/Mesh/FieldTopology.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULE/Core/JouleConfig.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include <Eigen/Dense>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

static constexpr int32 GWeldPositionChunk = 256;
static constexpr int32 GLeafSurfaceTriChunk = 512;

static std::vector<JOULE::FLeaf> BuildWorkingLeaves(const JOULE::FFieldLattice& Skeleton)
{
	std::vector<JOULE::FLeaf> Leaves;
	Leaves.reserve(Skeleton.Leaves.size());

	for (const std::array<int32, 4>& Cell : Skeleton.Leaves)
	{
		JOULE::FLeaf Leaf;
		Leaf.Depth = Cell[0];
		for (int32 k = 0; k < 3; ++k)
		{
			Leaf.I[k] = Cell[k + 1];
		}

		Leaves.push_back(std::move(Leaf));
	}

	return Leaves;
}

static std::vector<JOULE::Vec3> BuildTriCentroids(const JOULE::MatX& VRest, const JOULE::MatXi& F, int32 FaceCount)
{
	std::vector<JOULE::Vec3> TriCentroids(FaceCount);
	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		TriCentroids[Tri] = (VRest.row(F(Tri, 0)) + VRest.row(F(Tri, 1)) + VRest.row(F(Tri, 2))).transpose() / 3.0;
	}

	return TriCentroids;
}

static std::vector<int32> BuildVertIncidentTri(const JOULE::MatXi& F, int32 VertCount, int32 FaceCount)
{
	std::vector<int32> VertIncidentTri(VertCount, -1);
	for (int32 Tri = FaceCount - 1; Tri >= 0; --Tri)
	{
		for (int32 k = 0; k < 3; ++k)
		{
			VertIncidentTri[F(Tri, k)] = Tri;
		}
	}

	return VertIncidentTri;
}

static std::vector<JOULE::FFieldSample> BuildQuadratureSamples(const JOULE::MatX& VRest, const JOULE::MatXi& F, int32 TotalSamples)
{
	JOULE::FFieldSampleConfig SampleConfig;
	SampleConfig.TotalSamples = TotalSamples;
	return JOULE::BuildFieldSamples(VRest, F, SampleConfig);
}

static void ResolveVertexLeaves(const JOULE::FFieldTopology& Topology, const JOULE::MatX& VRest, int32 VertCount,
	const std::unordered_map<uint64, int32>& CellLeaf, int32 FineDepth, const JOULE::Vec3& PMin, double Scale, int32 Res,
	const std::vector<JOULE::Vec3>& TriCentroids, const std::vector<int32>& VertIncidentTri,
	std::vector<int32>& VertLeaf, int32& OverrideReadCount, int32& OverrideNoTriCount,
	int32& StrandedCount, int32& UnrescuedCount)
{
	for (int32 Vert = 0; Vert < VertCount; ++Vert)
	{
		if (Topology.VoxOverrides().count(Vert) > 0 && VertIncidentTri[Vert] >= 0)
		{
			const int32 OverrideLeaf = JOULE::LeafAtPoint(CellLeaf, FineDepth, PMin, Scale, Res, TriCentroids[VertIncidentTri[Vert]]);
			if (OverrideLeaf >= 0)
			{
				VertLeaf[Vert] = OverrideLeaf;
				++OverrideReadCount;
				continue;
			}

			// Centroid outside the tree -> coverage is broken; fall back to the position.
			++OverrideNoTriCount;
		}

		VertLeaf[Vert] = JOULE::ResolveLeaf(CellLeaf, FineDepth, PMin, Scale, Res, TriCentroids,
		                             VRest.row(Vert).transpose(), VertIncidentTri[Vert], StrandedCount, UnrescuedCount);
	}
}

static void ResolveElementLeaves(const std::vector<JOULE::FFieldSample>& Samples, int32 ElemCount, int32 FaceCount,
	const std::unordered_map<uint64, int32>& CellLeaf, int32 FineDepth, const JOULE::Vec3& PMin, double Scale, int32 Res,
	const std::vector<JOULE::Vec3>& TriCentroids, std::vector<JOULE::Vec3>& ElemPoints, std::vector<int32>& ElemLeaf,
	int32& StrandedCount, int32& UnrescuedCount)
{
	for (int32 Elem = 0; Elem < ElemCount; ++Elem)
	{
		ElemPoints[Elem] = (ElemCount == FaceCount) ? TriCentroids[Samples[Elem].Tri] : Samples[Elem].Pos;
		ElemLeaf[Elem] = JOULE::ResolveLeaf(CellLeaf, FineDepth, PMin, Scale, Res, TriCentroids,
		                             ElemPoints[Elem], Samples[Elem].Tri, StrandedCount, UnrescuedCount);
	}
}

static std::vector<std::vector<int32>> BuildLeafTris(int32 FaceCount, int32 LeafCount,
	const std::vector<JOULE::Vec3>& TriCentroids, const std::unordered_map<uint64, int32>& CellLeaf,
	const JOULE::Vec3& PMin, double FineWidth, int32 FineDepth)
{
	std::vector<std::vector<int32>> LeafTris(LeafCount);

	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		const JOULE::Vec3& Centroid = TriCentroids[Tri];
		const int32 CellX = static_cast<int32>(std::floor((Centroid(0) - PMin(0)) / FineWidth));
		const int32 CellY = static_cast<int32>(std::floor((Centroid(1) - PMin(1)) / FineWidth));
		const int32 CellZ = static_cast<int32>(std::floor((Centroid(2) - PMin(2)) / FineWidth));
		const int32 Leaf = JOULE::FFieldLattice::LeafAtFineCell(CellLeaf, FineDepth, CellX, CellY, CellZ);

		if (Leaf >= 0)
		{
			LeafTris[Leaf].push_back(Tri);
		}
	}

	return LeafTris;
}

struct FLeafTriHit
{
	/** Leaf the triangle overlaps */
	int32 Leaf = -1;

	/** Overlapping triangle */
	int32 Tri = -1;
};

static void CollectLeafSurfaceHits(const JOULE::MatX& VRest, const JOULE::MatXi& F, int32 Tri,
	const std::vector<JOULE::FLeaf>& Leaves, const std::unordered_map<uint64, int32>& CellLeaf,
	const JOULE::Vec3& PMin, double RootWidth, double FineWidth, int32 FineDepth,
	std::vector<JOULE::Vec3>& Clip, std::vector<FLeafTriHit>& OutHits)
{
	const int32 FineCells = 1 << FineDepth;
	const JOULE::Vec3 A = VRest.row(F(Tri, 0)).transpose();
	const JOULE::Vec3 B = VRest.row(F(Tri, 1)).transpose();
	const JOULE::Vec3 C = VRest.row(F(Tri, 2)).transpose();
	const JOULE::Vec3 TriLo = A.cwiseMin(B).cwiseMin(C);
	const JOULE::Vec3 TriHi = A.cwiseMax(B).cwiseMax(C);

	int32 CellLo[3];
	int32 CellHi[3];
	for (int32 k = 0; k < 3; ++k)
	{
		CellLo[k] = std::min(FineCells - 1, std::max(0, static_cast<int32>(std::floor((TriLo(k) - PMin(k)) / FineWidth))));
		CellHi[k] = std::min(FineCells - 1, std::max(0, static_cast<int32>(std::floor((TriHi(k) - PMin(k)) / FineWidth))));
	}

	std::set<int32> Seen;
	for (int32 X = CellLo[0]; X <= CellHi[0]; ++X)
	{
		for (int32 Y = CellLo[1]; Y <= CellHi[1]; ++Y)
		{
			for (int32 Z = CellLo[2]; Z <= CellHi[2]; ++Z)
			{
				const int32 Leaf = JOULE::FFieldLattice::LeafAtFineCell(CellLeaf, FineDepth, X, Y, Z);
				if (Leaf < 0 || !Seen.insert(Leaf).second)
				{
					continue;
				}

				JOULE::Vec3 Lo;
				JOULE::Vec3 Hi;
				JOULE::CellBox(PMin, RootWidth, Leaves[Leaf].Depth, Leaves[Leaf].I, Lo, Hi);
				Clip.clear();
				JOULE::Geometry::ClipTriangleToVoxel(A, B, C, Lo, Hi, Clip);
				if (Clip.size() >= 3)
				{
					OutHits.push_back({Leaf, Tri});
				}
			}
		}
	}
}

static std::vector<std::vector<int32>> BuildLeafSurfaceTris(const JOULE::MatX& VRest, const JOULE::MatXi& F, int32 FaceCount,
	const std::vector<JOULE::FLeaf>& Leaves, const std::unordered_map<uint64, int32>& CellLeaf,
	const JOULE::Vec3& PMin, double RootWidth, double FineWidth, int32 FineDepth)
{
	// Every leaf a triangle overlaps: the fine cells of its bounding box name the candidates, the clip confirms them
	const int32 ChunkCount = (FaceCount + GLeafSurfaceTriChunk - 1) / GLeafSurfaceTriChunk;
	std::vector<std::vector<FLeafTriHit>> ChunkHits(ChunkCount);

	ParallelFor(ChunkCount, [&VRest, &F, &Leaves, &CellLeaf, &PMin, RootWidth, FineWidth, FineDepth, FaceCount, &ChunkHits](int32 Chunk)
	{
		std::vector<JOULE::Vec3> Clip;
		const int32 End = std::min(FaceCount, (Chunk + 1) * GLeafSurfaceTriChunk);
		for (int32 Tri = Chunk * GLeafSurfaceTriChunk; Tri < End; ++Tri)
		{
			CollectLeafSurfaceHits(VRest, F, Tri, Leaves, CellLeaf, PMin, RootWidth, FineWidth, FineDepth, Clip, ChunkHits[Chunk]);
		}
	});

	// Leaf lists in triangle order, as the serial sweep produced them
	std::vector<std::vector<int32>> LeafTris(Leaves.size());
	for (const std::vector<FLeafTriHit>& Hits : ChunkHits)
	{
		for (const FLeafTriHit& Hit : Hits)
		{
			LeafTris[Hit.Leaf].push_back(Hit.Tri);
		}
	}

	return LeafTris;
}

// TODO: Remove
struct FWeldContext
{
	const JOULE::FBuildContext& Ctx;
	const JOULE::FMesh& Mesh;
	const JOULE::MatX& VRest;
	const JOULE::MatXi& F;
	const std::unordered_map<uint64, int32>& CellLeaf;
	const JOULE::FCutSet& CutSet;
	const std::vector<std::vector<int32>>& LeafTris;
	const std::vector<std::vector<int32>>& LeafSurfaceTris;
	const JOULE::Vec3& PMin;
	double FineWidth;
	int32 FineDepth;
};

static std::set<int32> CollectLocalVerts(const FWeldContext& Weld, int32 Leaf, const JOULE::Vec3& CornerWorld)
{
	std::set<int32> Out;
	for (int32 Tri : Weld.LeafTris[Leaf])
	{
		for (int32 k = 0; k < 3; ++k)
		{
			const int32 Vert = Weld.F(Tri, k);
			if ((Weld.VRest.row(Vert).transpose() - CornerWorld).cwiseAbs().maxCoeff() < JOULE::GWeldLocalCells * Weld.FineWidth)
			{
				Out.insert(Vert);
			}
		}
	}

	std::set<int32> Frontier = Out;
	for (int32 Ring = 0; Ring < JOULE::GWeldLocalRings; ++Ring)
	{
		std::set<int32> Next;
		for (int32 Vert : Frontier)
		{
			for (int32 Neighbor : Weld.Mesh.VNeighbor[Vert])
			{
				if (!Out.count(Neighbor))
				{
					Next.insert(Neighbor);
				}
			}
		}

		Out.insert(Next.begin(), Next.end());
		Frontier.swap(Next);
	}

	return Out;
}

static void CollectCornerPositions(const FWeldContext& Weld, int32 LeafCount, const std::vector<JOULE::FLeaf>& Leaves,
	std::vector<std::array<int32, 3>>& PositionCoords)
{
	std::unordered_set<uint64> PositionSeen;
	PositionSeen.reserve(LeafCount * 8);

	for (const JOULE::FLeaf& Leaf : Leaves)
	{
		const int32 Shift = Weld.FineDepth - Leaf.Depth;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			int32 Coord[3];
			for (int32 k = 0; k < 3; ++k)
			{
				Coord[k] = (Leaf.I[k] + JOULE::GCornerOffsets[Corner][k]) << Shift;
			}

			if (PositionSeen.insert(JOULE::NodeKey(Coord[0], Coord[1], Coord[2])).second)
			{
				PositionCoords.push_back({Coord[0], Coord[1], Coord[2]});
			}
		}
	}
}

static void ApplyRimCompletion(const FWeldContext& Weld, const int32 P[3], bool bAxisRimSevered[3])
{
	if (Weld.Ctx.Config.Lattice.bWeldRimComplete)
	{
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const int32 U = (Axis + 1) % 3;
			const int32 V = (Axis + 2) % 3;
			for (int32 Quadrant = 0; Quadrant < 4 && !bAxisRimSevered[Axis]; ++Quadrant)
			{
				int32 Face[3] = {};
				Face[Axis] = P[Axis];
				Face[U] = P[U] - (Quadrant & 1);
				Face[V] = P[V] - ((Quadrant >> 1) & 1);
				if (Face[U] < 0 || Face[V] < 0)
				{
					// Domain-edge corner: no cell, so no recordable face.
					continue;
				}

				bAxisRimSevered[Axis] = Weld.CutSet.IsCut(Weld.FineDepth, Axis, Face);
			}
		}
	}
}

struct FVertUnionFind
{
	/** Parent per mesh vertex, -1 while untouched */
	std::vector<int32> Parent;

	/** Vertices touched since the last reset */
	std::vector<int32> Touched;
};

static void ResetVertUnionFind(FVertUnionFind& Verts)
{
	for (int32 Vert : Verts.Touched)
	{
		Verts.Parent[Vert] = -1;
	}
	Verts.Touched.clear();
}

static int32 FindVertRoot(FVertUnionFind& Verts, int32 Vert)
{
	if (Verts.Parent[Vert] < 0)
	{
		Verts.Parent[Vert] = Vert;
		Verts.Touched.push_back(Vert);

		return Vert;
	}

	int32 Root = Verts.Parent[Vert];
	while (Verts.Parent[Root] != Root)
	{
		Root = Verts.Parent[Root];
	}
	Verts.Parent[Vert] = Root;

	return Root;
}

static bool GroupOctantsByConnectivity(const FWeldContext& Weld, FVertUnionFind& Verts, const int32 OctantLeaf[8], int32 OutGroup[8])
{
	// Surface pieces within the block: vertices joined through the triangles the eight cells hold
	ResetVertUnionFind(Verts);
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		if (OctantLeaf[Octant] < 0)
		{
			continue;
		}

		for (int32 Tri : Weld.LeafSurfaceTris[OctantLeaf[Octant]])
		{
			for (int32 k = 0; k < 2; ++k)
			{
				const int32 RootA = FindVertRoot(Verts, Weld.F(Tri, k));
				const int32 RootB = FindVertRoot(Verts, Weld.F(Tri, k + 1));
				if (RootA != RootB)
				{
					Verts.Parent[RootA] = RootB;
				}
			}
		}
	}

	std::set<int32> Pieces[8];
	int32 Occupied = 0;
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		if (OctantLeaf[Octant] < 0)
		{
			continue;
		}

		for (int32 Tri : Weld.LeafSurfaceTris[OctantLeaf[Octant]])
		{
			Pieces[Octant].insert(FindVertRoot(Verts, Weld.F(Tri, 0)));
		}
		Occupied += Pieces[Octant].empty() ? 0 : 1;
	}
	if (Occupied == 0)
	{
		return false;
	}

	// Octants sharing a piece are one group
	int32 Parents[8];
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		Parents[Octant] = Octant;
	}
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		for (int32 Other = Octant + 1; Other < 8; ++Other)
		{
			bool bShared = false;
			for (int32 Piece : Pieces[Octant])
			{
				bShared = bShared || Pieces[Other].count(Piece) > 0;
			}

			const int32 RootA = JOULE::FindOctantRoot(Parents, Octant);
			const int32 RootB = JOULE::FindOctantRoot(Parents, Other);
			if (bShared && RootA != RootB)
			{
				Parents[RootA] = RootB;
			}
		}
	}

	// An octant without surface follows the nearest octant that has some: face, then edge, then diagonal neighbour
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		if (!Pieces[Octant].empty())
		{
			continue;
		}

		int32 Nearest = -1;
		for (int32 Other = 0; Other < 8 && Nearest < 0; ++Other)
		{
			const int32 Delta = Octant ^ Other;
			if (!Pieces[Other].empty() && (Delta == 1 || Delta == 2 || Delta == 4))
			{
				Nearest = Other;
			}
		}
		for (int32 Other = 0; Other < 8 && Nearest < 0; ++Other)
		{
			const int32 Delta = Octant ^ Other;
			if (!Pieces[Other].empty() && (Delta == 3 || Delta == 5 || Delta == 6))
			{
				Nearest = Other;
			}
		}
		for (int32 Other = 0; Other < 8 && Nearest < 0; ++Other)
		{
			if (!Pieces[Other].empty())
			{
				Nearest = Other;
			}
		}

		const int32 RootA = JOULE::FindOctantRoot(Parents, Octant);
		const int32 RootB = JOULE::FindOctantRoot(Parents, Nearest);
		if (RootA != RootB)
		{
			Parents[RootA] = RootB;
		}
	}

	std::set<int32> Groups;
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		OutGroup[Octant] = JOULE::FindOctantRoot(Parents, Octant);
		if (OctantLeaf[Octant] >= 0)
		{
			Groups.insert(OutGroup[Octant]);
		}
	}

	return Groups.size() > 1;
}

static bool UnionFaceAdjacentOctants(const FWeldContext& Weld, const int32 P[3], const int32 OctantLeaf[8],
	const bool bAxisRimSevered[3], const int32* Group, int32 Parents[8])
{
	bool bCutIncident = false;
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		if (OctantLeaf[Octant] < 0)
		{
			continue;
		}

		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const int32 Bit = 4 >> Axis;
			if (Octant & Bit)
			{
				// Walk each lo->hi pair once.
				continue;
			}

			const int32 HiOctant = Octant | Bit;
			if (OctantLeaf[HiOctant] < 0)
			{
				continue;
			}

			// The shared face is the LO-side face of the HI cell, so its plane coord is P[Axis].
			const int32 Face[3] = {P[0] + ((HiOctant & 4) ? 0 : -1), P[1] + ((HiOctant & 2) ? 0 : -1),
			                       P[2] + ((HiOctant & 1) ? 0 : -1)};
			if (bAxisRimSevered[Axis] || Weld.CutSet.IsCut(Weld.FineDepth, Axis, Face))
			{
				bCutIncident = true;
				continue;
			}

			// Unconnected surface on the two sides of the face
			if (Group && Group[Octant] != Group[HiOctant])
			{
				bCutIncident = true;
				continue;
			}

			const int32 RootLo = JOULE::FindOctantRoot(Parents, Octant);
			const int32 RootHi = JOULE::FindOctantRoot(Parents, HiOctant);
			if (RootLo != RootHi)
			{
				Parents[RootLo] = RootHi;
			}
		}
	}

	return bCutIncident;
}

static void UnionDiagonalProvenance(const FWeldContext& Weld, const int32 P[3], const int32 OctantLeaf[8], const int32* Group, int32 Parents[8])
{
	JOULE::Vec3 CornerWorld;
	for (int32 k = 0; k < 3; ++k)
	{
		CornerWorld(k) = Weld.PMin(k) + P[k] * Weld.FineWidth;
	}

	std::map<int32, std::set<int32>> ProvenanceCache;

	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		const int32 LeafA = OctantLeaf[Octant];
		if (LeafA < 0)
		{
			continue;
		}

		for (int32 Other = Octant + 1; Other < 8; ++Other)
		{
			const int32 LeafB = OctantLeaf[Other];
			const int32 Delta = Octant ^ Other;
			if (LeafB < 0 || Delta == 1 || Delta == 2 || Delta == 4)
			{
				// Absent, or face-adjacent (handled above).
				continue;
			}

			if (Group && Group[Octant] != Group[Other])
			{
				continue;
			}

			const int32 RootA = JOULE::FindOctantRoot(Parents, Octant);
			const int32 RootB = JOULE::FindOctantRoot(Parents, Other);
			if (RootA == RootB)
			{
				continue;
			}

			if (LeafA != LeafB)
			{
				if (!ProvenanceCache.count(LeafA))
				{
					ProvenanceCache.emplace(LeafA, CollectLocalVerts(Weld, LeafA, CornerWorld));
				}

				if (!ProvenanceCache.count(LeafB))
				{
					ProvenanceCache.emplace(LeafB, CollectLocalVerts(Weld, LeafB, CornerWorld));
				}

				const std::map<int32, std::set<int32>>::const_iterator FoundA = ProvenanceCache.find(LeafA);
				const std::map<int32, std::set<int32>>::const_iterator FoundB = ProvenanceCache.find(LeafB);
				JOULE_CHECK(FoundA != ProvenanceCache.end() && FoundB != ProvenanceCache.end());
				const std::set<int32>& VertsA = FoundA->second;
				const std::set<int32>& VertsB = FoundB->second;
				if (!VertsA.empty() && !VertsB.empty())
				{
					bool bShared = false;
					for (int32 Vert : VertsA)
					{
						if (VertsB.count(Vert))
						{
							bShared = true;
							break;
						}
					}

					if (!bShared)
					{
						// Two local sheets, no voucher: never wormhole.
						continue;
					}
				}
			}

			Parents[RootA] = RootB;
		}
	}
}

static void AssignComponentSlots(const FWeldContext& Weld, const int32 P[3], const int32 OctantLeaf[8], int32 Parents[8],
	std::vector<JOULE::FLeaf>& Leaves, std::vector<std::array<int32, 3>>& NodeCoords,
	std::vector<std::vector<int32>>& NodeLeaves)
{
	int32 ComponentNode[8];
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		ComponentNode[Octant] = -1;
	}

	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		int32 Corner = 0;
		if (OctantLeaf[Octant] < 0 || !JOULE::CornerOfLeaf(Leaves[OctantLeaf[Octant]], Weld.FineDepth, P, Corner))
		{
			continue;
		}

		const int32 Root = JOULE::FindOctantRoot(Parents, Octant);
		if (ComponentNode[Root] < 0)
		{
			ComponentNode[Root] = static_cast<int32>(NodeCoords.size());
			NodeCoords.push_back({P[0], P[1], P[2]});
			NodeLeaves.emplace_back();
		}

		Leaves[OctantLeaf[Octant]].Corner[Corner] = ComponentNode[Root];
	}

	// Every leaf in the component -- hanging ones included -- is a candidate coarsest leaf.
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		if (OctantLeaf[Octant] < 0)
		{
			continue;
		}

		const int32 Root = JOULE::FindOctantRoot(Parents, Octant);
		if (ComponentNode[Root] >= 0)
		{
			NodeLeaves[ComponentNode[Root]].push_back(OctantLeaf[Octant]);
		}
	}
}

struct FWeldCorner
{
	/** Leaf in each of the eight cells around the position */
	int32 OctantLeaf[8];

	/** Octant union-find after the face, rim and provenance unions */
	int32 Parents[8];

	/** Unconnected surface pieces kept the octants on separate slots */
	bool bGrouped = false;
};

static void ResolveWeldCorner(const FWeldContext& Weld, FVertUnionFind& Verts, bool bConnectivity,
	const std::array<int32, 3>& Position, FWeldCorner& Out)
{
	const int32 P[3] = {Position[0], Position[1], Position[2]};

	// Octant o: bit (4>>axis) clear = the cell BELOW the position on that axis, set = above.
	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		Out.OctantLeaf[Octant] = JOULE::FFieldLattice::LeafAtFineCell(Weld.CellLeaf, Weld.FineDepth,
		                                                       P[0] + ((Octant & 4) ? 0 : -1),
		                                                       P[1] + ((Octant & 2) ? 0 : -1),
		                                                       P[2] + ((Octant & 1) ? 0 : -1));
	}

	for (int32 Octant = 0; Octant < 8; ++Octant)
	{
		Out.Parents[Octant] = Octant;
	}

	bool bAxisRimSevered[3] = {false, false, false};
	ApplyRimCompletion(Weld, P, bAxisRimSevered);

	// Unconnected surface pieces around the corner keep their cells on separate slots
	int32 Group[8];
	Out.bGrouped = bConnectivity && GroupOctantsByConnectivity(Weld, Verts, Out.OctantLeaf, Group);

	const bool bCutIncident = UnionFaceAdjacentOctants(Weld, P, Out.OctantLeaf, bAxisRimSevered, Out.bGrouped ? Group : nullptr, Out.Parents);

	if (!bCutIncident)
	{
		UnionDiagonalProvenance(Weld, P, Out.OctantLeaf, Out.bGrouped ? Group : nullptr, Out.Parents);
	}
}

static void WeldCornerSlots(const FWeldContext& Weld, int32 LeafCount, std::vector<JOULE::FLeaf>& Leaves,
	std::vector<std::array<int32, 3>>& NodeCoords, std::vector<std::vector<int32>>& NodeLeaves, int32& OutConnectivitySplits)
{
	std::vector<std::array<int32, 3>> PositionCoords;
	CollectCornerPositions(Weld, LeafCount, Leaves, PositionCoords);

	const bool bConnectivity = Weld.Ctx.Config.Lattice.bWeldConnectivity;
	const int32 PositionCount = static_cast<int32>(PositionCoords.size());
	const int32 VertCount = static_cast<int32>(Weld.VRest.rows());
	const int32 ChunkCount = (PositionCount + GWeldPositionChunk - 1) / GWeldPositionChunk;

	// Every corner resolves its octant components on its own
	std::vector<FWeldCorner> Corners(PositionCount);
	ParallelFor(ChunkCount, [&Weld, &PositionCoords, &Corners, bConnectivity, PositionCount, VertCount](int32 Chunk)
	{
		FVertUnionFind Verts;
		Verts.Parent.assign(VertCount, -1);

		const int32 End = std::min(PositionCount, (Chunk + 1) * GWeldPositionChunk);
		for (int32 Position = Chunk * GWeldPositionChunk; Position < End; ++Position)
		{
			ResolveWeldCorner(Weld, Verts, bConnectivity, PositionCoords[Position], Corners[Position]);
		}
	});

	// Slot ids follow in position order
	OutConnectivitySplits = 0;
	for (int32 Position = 0; Position < PositionCount; ++Position)
	{
		const int32 P[3] = {PositionCoords[Position][0], PositionCoords[Position][1], PositionCoords[Position][2]};
		FWeldCorner& Corner = Corners[Position];
		OutConnectivitySplits += Corner.bGrouped ? 1 : 0;
		AssignComponentSlots(Weld, P, Corner.OctantLeaf, Corner.Parents, Leaves, NodeCoords, NodeLeaves);
	}
}

static void ClassifyHangingNodes(int32 SlotCount, int32 FineDepth, const std::vector<std::array<int32, 3>>& NodeCoords,
	const std::vector<std::vector<int32>>& NodeLeaves, const std::vector<JOULE::FLeaf>& Leaves,
	std::vector<JOULE::FProlongRow>& RawRows, std::vector<char>& IsMaster)
{
	for (int32 Node = 0; Node < SlotCount; ++Node)
	{
		const int32 X = NodeCoords[Node][0];
		const int32 Y = NodeCoords[Node][1];
		const int32 Z = NodeCoords[Node][2];

		int32 CoarsestLeaf = -1;
		int32 CoarsestDepth = FineDepth + 1;
		for (int32 Leaf : NodeLeaves[Node])
		{
			if (Leaves[Leaf].Depth < CoarsestDepth)
			{
				CoarsestDepth = Leaves[Leaf].Depth;
				CoarsestLeaf = Leaf;
			}
		}

		if (CoarsestLeaf < 0)
		{
			// Isolated (shouldn't happen) -> leave as master.
			continue;
		}

		const JOULE::FLeaf& Owner = Leaves[CoarsestLeaf];
		const int32 Shift = FineDepth - Owner.Depth;
		const int32 Width = 1 << Shift;

		// Owner's corner-0 finest coords + which of the owner's faces/edges the node lies on.
		const int32 Base[3] = {Owner.I[0] << Shift, Owner.I[1] << Shift, Owner.I[2] << Shift};

		// Node coords local to the owner, in [0, Width].
		const int32 Local[3] = {X - Base[0], Y - Base[1], Z - Base[2]};

		int32 OnLo[3];
		int32 OnHi[3];
		int32 InteriorAxes = 0;
		double Frac[3];

		for (int32 k = 0; k < 3; ++k)
		{
			OnLo[k] = (Local[k] == 0);
			OnHi[k] = (Local[k] == Width);
			Frac[k] = static_cast<double>(Local[k]) / Width;
			if (!OnLo[k] && !OnHi[k])
			{
				++InteriorAxes;
			}
		}

		if (InteriorAxes == 0)
		{
			// A corner of the owner -> master.
			continue;
		}

		// Hanging: bilinear/linear over the owner's corners on the incident face/edge.
		IsMaster[Node] = 0;
		JOULE::FProlongRow& Row = RawRows[Node];

		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			double Weight = 1.0;
			bool bContributes = true;
			for (int32 k = 0; k < 3; ++k)
			{
				if (OnLo[k])
				{
					if (JOULE::GCornerOffsets[Corner][k] != 0)
					{
						bContributes = false;
						break;
					}
				}
				else if (OnHi[k])
				{
					if (JOULE::GCornerOffsets[Corner][k] != 1)
					{
						bContributes = false;
						break;
					}
				}
				else
				{
					// Interior axis -> interpolate.
					Weight *= (JOULE::GCornerOffsets[Corner][k] ? Frac[k] : 1.0 - Frac[k]);
				}
			}

			if (!bContributes || Weight == 0.0)
			{
				continue;
			}

			Row.Master.push_back(Owner.Corner[Corner]);
			Row.Weight.push_back(Weight);
		}
	}
}

static JOULE::FProlongation BuildProlongation(int32 SlotCount, const std::vector<JOULE::FProlongRow>& RawRows,
	const std::vector<char>& IsMaster, std::vector<int32>& MasterIds, int32& MasterCount)
{
	for (int32 Node = 0; Node < SlotCount; ++Node)
	{
		if (IsMaster[Node])
		{
			MasterIds[Node] = MasterCount++;
		}
	}

	JOULE::FProlongation Prolong;
	Prolong.NumSlots = SlotCount;
	Prolong.NumMasters = MasterCount;
	Prolong.RowPtr.assign(SlotCount + 1, 0);

	std::vector<std::unordered_map<int32, double>> Resolved(SlotCount);

	for (int32 Node = 0; Node < SlotCount; ++Node)
	{
		const std::unordered_map<int32, double>& Row = JOULE::ResolveMasters(Node, RawRows, IsMaster, MasterIds, Resolved);
		Prolong.RowPtr[Node] = static_cast<int32>(Prolong.Master.size());

		for (const auto& [MasterDof, MasterWeight] : Row)
		{
			Prolong.Master.push_back(MasterDof);
			Prolong.Weight.push_back(MasterWeight);
		}
	}

	Prolong.RowPtr[SlotCount] = static_cast<int32>(Prolong.Master.size());

	return Prolong;
}

static void LogCouplingDiagnostics(const JOULE::FCutSet& CutSet, int32 Res, int32 SlotCount, int32 MasterCount)
{
	int32 CutsDeepCount = 0;

	for (const JOULE::FCutFace& Face : CutSet.All())
	{
		if (Face.Depth > JOULE::DepthOfRes(Res))
		{
			++CutsDeepCount;
		}
	}

	JOULE_LOG(Display, Adaptive, "Coupling: slots=%d masters=%d hanging=%d cuts=%d(deep=%d)",
		SlotCount, MasterCount, SlotCount - MasterCount, CutSet.Num(), CutsDeepCount);
}

static void FillSlotPositions(JOULE::FAdaptiveGrid& Out, const JOULE::Vec3& PMin, double RootWidth, int32 FineDepth,
	int32 SlotCount, int32 MasterCount, const std::vector<std::array<int32, 3>>& NodeCoords,
	const std::vector<int32>& MasterIds)
{
	const double FinestCellWidth = RootWidth / static_cast<double>(int64(1) << FineDepth);
	Out.SlotPos = JOULE::MatX::Zero(SlotCount, 3);
	Out.MasterPos = JOULE::MatX::Zero(MasterCount, 3);

	for (int32 Node = 0; Node < SlotCount; ++Node)
	{
		for (int32 k = 0; k < 3; ++k)
		{
			Out.SlotPos(Node, k) = PMin(k) + NodeCoords[Node][k] * FinestCellWidth;
		}

		if (MasterIds[Node] >= 0)
		{
			Out.MasterPos.row(MasterIds[Node]) = Out.SlotPos.row(Node);
		}
	}
}

static void FillLeafBoxes(JOULE::FAdaptiveGrid& Out, const JOULE::Vec3& PMin, double RootWidth, int32 LeafCount,
	int32 FineDepth, const std::vector<JOULE::FLeaf>& Leaves)
{
	Out.LeafBox = JOULE::MatX::Zero(LeafCount, 6);
	Out.LeafDepth = JOULE::VecXi::Zero(LeafCount);
	Out.LeafI = JOULE::MatXi::Zero(LeafCount, 3);
	Out.LatticeDepth = FineDepth;

	// TEMP (cut-decoupling study).
	Out.LeafCorner = JOULE::MatXi::Constant(LeafCount, 8, -1);

	for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
	{
		JOULE::Vec3 LeafLo;
		JOULE::Vec3 LeafHi;
		JOULE::CellBox(PMin, RootWidth, Leaves[Leaf].Depth, Leaves[Leaf].I, LeafLo, LeafHi);

		for (int32 k = 0; k < 3; ++k)
		{
			Out.LeafBox(Leaf, k) = LeafLo(k);
			Out.LeafBox(Leaf, k + 3) = LeafHi(k);
		}

		Out.LeafDepth(Leaf) = Leaves[Leaf].Depth;

		for (int32 k = 0; k < 3; ++k)
		{
			Out.LeafI(Leaf, k) = Leaves[Leaf].I[k];
		}

		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			Out.LeafCorner(Leaf, Corner) = Leaves[Leaf].Corner[Corner];
		}
	}
}

static void FillVertexBinding(JOULE::FAdaptiveGrid& Out, const JOULE::MatX& VRest, const JOULE::Vec3& PMin,
	double RootWidth, int32 VertCount, const std::vector<JOULE::FLeaf>& Leaves, const std::vector<int32>& VertLeaf)
{
	Out.FracVert = JOULE::MatX::Zero(VertCount, 3);
	Out.VDof = JOULE::MatXi::Zero(VertCount, 8);

	for (int32 Vert = 0; Vert < VertCount; ++Vert)
	{
		const JOULE::Vec3 P = VRest.row(Vert).transpose();
		const JOULE::FLeaf& Leaf = Leaves[VertLeaf[Vert]];
		JOULE::Vec3 LeafLo;
		JOULE::Vec3 LeafHi;
		JOULE::CellBox(PMin, RootWidth, Leaf.Depth, Leaf.I, LeafLo, LeafHi);
		const JOULE::Vec3 Width = (LeafHi - LeafLo).cwiseMax(1e-30);

		for (int32 k = 0; k < 3; ++k)
		{
			Out.FracVert(Vert, k) = std::min(1.0, std::max(0.0, (P(k) - LeafLo(k)) / Width(k)));
		}

		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			Out.VDof(Vert, Corner) = Leaf.Corner[Corner];
		}
	}
}

static void AllocateElementOperators(JOULE::FAdaptiveGrid& Out, int32 ElemCount, double Scale)
{
	Out.NumElems = ElemCount;
	Out.ElemTri = JOULE::VecXi::Zero(ElemCount);
	Out.ElemPos = JOULE::MatX::Zero(ElemCount, 3);
	Out.CornerIdx = JOULE::MatXi::Zero(ElemCount, 8);
	Out.ElemFrac = JOULE::MatX::Zero(ElemCount, 3);
	Out.ElemBary = JOULE::MatX::Zero(ElemCount, 3);
	Out.GMat.resize(ElemCount);
	Out.Nu = JOULE::MatX::Zero(ElemCount, 3);
	Out.Area = JOULE::VecX::Zero(ElemCount);
	Out.R = JOULE::VecX::Constant(ElemCount, 1.0 / (Scale * Scale));
}

struct FLipAudit
{
	int32 GroupCount = 0;
	int32 SeparatedCount = 0;
	int32 DecoupledCount = 0;
	int32 WeldedFaceCount = 0;
	int32 SharedEdgeCount = 0;
	int32 SharedCornerCount = 0;
};

static FLipAudit AuditLipSeparation(const JOULE::FFieldTopology& Topology, const JOULE::MatX& VRest, int32 VertCount,
	const std::vector<int32>& VertLeaf, const JOULE::FAdaptiveGrid& Out)
{
	FLipAudit Lips;

	std::map<std::array<double, 3>, std::vector<int32>> GroupsByPosition;

	for (const auto& [Vert, OverrideCell] : Topology.VoxOverrides())
	{
		if (Vert >= 0 && Vert < VertCount)
		{
			GroupsByPosition[{VRest(Vert, 0), VRest(Vert, 1), VRest(Vert, 2)}].push_back(Vert);
		}
	}

	for (const auto& [GroupPos, GroupVerts] : GroupsByPosition)
	{
		if (GroupVerts.size() < 2)
		{
			continue;
		}

		++Lips.GroupCount;

		std::set<int32> GroupLeaves;
		for (int32 Vert : GroupVerts)
		{
			GroupLeaves.insert(VertLeaf[Vert]);
		}

		if (GroupLeaves.size() == GroupVerts.size())
		{
			++Lips.SeparatedCount;
		}

		int32 MaxShared = 0;

		for (size_t i = 0; i < GroupVerts.size(); ++i)
		{
			for (size_t j = i + 1; j < GroupVerts.size(); ++j)
			{
				int32 Shared = 0;
				for (int32 CornerA = 0; CornerA < 8; ++CornerA)
				{
					for (int32 CornerB = 0; CornerB < 8; ++CornerB)
					{
						if (Out.VDof(GroupVerts[i], CornerA) == Out.VDof(GroupVerts[j], CornerB))
						{
							++Shared;
							break;
						}
					}
				}

				MaxShared = std::max(MaxShared, Shared);
			}
		}

		if (MaxShared == 0)
		{
			++Lips.DecoupledCount;
		}
		else if (MaxShared >= 4)
		{
			++Lips.WeldedFaceCount;
		}
		else if (MaxShared >= 2)
		{
			++Lips.SharedEdgeCount;
		}
		else
		{
			++Lips.SharedCornerCount;
		}
	}

	return Lips;
}

static void LogQuadratureDiagnostics(const JOULE::FAdaptiveGrid& Out, int32 FaceCount, int32 FieldSamplesTotal,
	int32 OverrideReadCount, int32 OverrideNoTriCount, const FLipAudit& Lips, int32 StrandedCount,
	int32 VertCount, int32 ElemCount, int32 UnrescuedCount)
{
	JOULE_LOG(Display, Adaptive, "Quadrature: elems=%d faces=%d budget=%d | overrides %d read (%d no tri) | LIPS %d/%d separated %d decoupled (%d welded-face, %d staircase-edge, %d staircase-corner) | STRANDED %d of %d (unrescued %d)",
		Out.NumElems, FaceCount, FieldSamplesTotal, OverrideReadCount, OverrideNoTriCount,
		Lips.SeparatedCount, Lips.GroupCount, Lips.DecoupledCount,
		Lips.WeldedFaceCount, Lips.SharedEdgeCount, Lips.SharedCornerCount,
		StrandedCount, VertCount + ElemCount, UnrescuedCount);
}

JOULE::FAdaptiveGrid JOULE::BuildAdaptiveGrid(const FBuildContext& Ctx, const FMesh& Mesh, const FFieldTopology& Topology,
                                              const FFieldLattice& Skeleton)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::BuildAdaptiveGrid);

	const FClock::time_point TimeStart = FClock::now();
	FClock::time_point TimeWeld{};
	FClock::time_point TimeProlong{};

	const FJOULEConfig& Settings = Ctx.Config;

	const MatX& VRest     = Mesh.VRest;
	const MatXi& F        = Mesh.F;
	const int32 VertCount = Mesh.NumVerts();
	const int32 FaceCount = Mesh.NumFaces();
	const Vec3 PMin         = Skeleton.PMin;
	const double Scale      = Skeleton.Scale;
	const int32 Res         = Skeleton.Res;
	const double RootWidth  = Skeleton.RootWidth;
	const int32 LeafCount   = Skeleton.NumLeaves;
	const int32 DeepestLeaf = Skeleton.DeepestLeaf;
	const std::unordered_map<uint64, int32>& CellLeaf = Skeleton.CellLeaf;

	std::vector<FLeaf> Leaves = BuildWorkingLeaves(Skeleton);

	const std::vector<Vec3> TriCentroids = BuildTriCentroids(VRest, F, FaceCount);

	const int32 FineDepth = std::max(DeepestLeaf, Topology.Cuts().MaxDepth());

	int32 StrandedCount  = 0;
	int32 UnrescuedCount = 0;

	const std::vector<int32> VertIncidentTri = BuildVertIncidentTri(F, VertCount, FaceCount);

	std::vector<FFieldSample> Samples = BuildQuadratureSamples(VRest, F, Settings.Lattice.FieldSamplesTotal);
	int32 ElemCount = static_cast<int32>(Samples.size());

	std::vector<Vec3> ElemPoints(ElemCount);
	std::vector<int32> ElemLeaf(ElemCount);
	std::vector<int32> VertLeaf(VertCount);

	int32 OverrideReadCount  = 0;
	int32 OverrideNoTriCount = 0;

	ResolveVertexLeaves(Topology, VRest, VertCount, CellLeaf, FineDepth, PMin, Scale, Res, TriCentroids,
		VertIncidentTri, VertLeaf, OverrideReadCount, OverrideNoTriCount, StrandedCount, UnrescuedCount);

	ResolveElementLeaves(Samples, ElemCount, FaceCount, CellLeaf, FineDepth, PMin, Scale, Res, TriCentroids,
		ElemPoints, ElemLeaf, StrandedCount, UnrescuedCount);

	FLeafSurface LeafSurface;
	int32 SurfaceElemCount = ElemCount;
	if (Settings.Lattice.FieldSamplesTotal > 0 && Settings.Lattice.FieldSamplesLeafFloor > 0)
	{
		LeafSurface = ClipSurfaceToLeaves(VRest, F, Leaves, CellLeaf, DeepestLeaf, PMin, RootWidth);
		const FLeafQuadratureStats LeafQuadrature = TopUpLeafQuadrature(VRest, F, Leaves, LeafSurface,
			Settings.Lattice.FieldSamplesLeafFloor, GLeafQuadratureSeed, Samples, ElemLeaf, ElemPoints);
		ElemCount = static_cast<int32>(Samples.size());
		SurfaceElemCount = ElemCount;
		JOULE_LOG(Display, Adaptive, "Leaf quadrature: floor %d over %d surface leaf(s), %d below the floor, +%d sample(s) -> %d, clipped area %.6g",
			Settings.Lattice.FieldSamplesLeafFloor, LeafQuadrature.SurfaceLeaves, LeafQuadrature.LeavesBelowFloor, LeafQuadrature.Added, ElemCount, LeafQuadrature.ClippedArea);

		if (Settings.Lattice.FieldVolumeWeight > 0.0)
		{
			const FVolumeQuadratureStats Volume = AddVolumeQuadrature(VRest, F, Leaves, LeafSurface, PMin, RootWidth,
				Settings.Lattice.FieldVolumeWeight, Settings.Lattice.FieldVolumeCornerWeight, Settings.Lattice.FieldVolumeInset, Samples, ElemLeaf, ElemPoints);
			ElemCount = static_cast<int32>(Samples.size());
			JOULE_LOG(Display, Adaptive, "Volume quadrature: %d corner(s) in %d leaf(s) below weight %.3g at the surface samples, +%d sample(s) at weight %.2f -> %d",
				Volume.Corners, Volume.Leaves, Settings.Lattice.FieldVolumeCornerWeight, Volume.Added, Settings.Lattice.FieldVolumeWeight, ElemCount);
		}
	}

	FCutSet CollarCuts = Topology.Cuts();
	GrowCutCollar(Mesh, PMin, RootWidth, CollarCuts, nullptr);

	std::vector<char> LeafInsulated;
	if (!Topology.OffGridSegments().empty())
	{
		LeafInsulated.assign(LeafCount, 0);
		const double DeepWidth = RootWidth / static_cast<double>(1 << DeepestLeaf);

		const auto LeafOfPoint = [&CellLeaf, &PMin, RootWidth, DeepestLeaf](const Vec3& P) -> int32
		{
			int32 Cell[3];
			for (int32 k = 0; k < 3; ++k)
			{
				const double Q = (P(k) - PMin(k)) / RootWidth * static_cast<double>(1 << DeepestLeaf);
				Cell[k] = static_cast<int32>(std::floor(Q));
				if (Cell[k] < 0 || Cell[k] >= (1 << DeepestLeaf))
				{
					return -1;
				}
			}
			for (int32 Depth = DeepestLeaf; Depth >= 0; --Depth)
			{
				const int32 Shift = DeepestLeaf - Depth;
				const auto Found = CellLeaf.find(CellKey(Depth, Cell[0] >> Shift, Cell[1] >> Shift, Cell[2] >> Shift));
				if (Found != CellLeaf.end())
				{
					return Found->second;
				}
			}
			return -1;
		};

		int32 InsulatedCount = 0;
		for (const std::array<Vec3, 2>& Segment : Topology.OffGridSegments())
		{
			const Vec3 Delta = Segment[1] - Segment[0];
			const int32 Steps = std::min(256, 1 + static_cast<int32>(Delta.norm() / (0.25 * DeepWidth)));
			for (int32 Step = 0; Step <= Steps; ++Step)
			{
				const Vec3 P = Segment[0] + Delta * (static_cast<double>(Step) / static_cast<double>(Steps));
				const int32 Leaf = LeafOfPoint(P);
				if (Leaf >= 0 && !LeafInsulated[Leaf])
				{
					LeafInsulated[Leaf] = 1;
					++InsulatedCount;

					for (int32 Axis = 0; Axis < 3; ++Axis)
					{
						FCutFace Face;
						Face.Depth = Leaves[Leaf].Depth;
						Face.Axis = Axis;
						for (int32 k = 0; k < 3; ++k)
						{
							Face.I[k] = Leaves[Leaf].I[k];
						}
						CollarCuts.Add(Face);
						Face.I[Axis] += 1;
						CollarCuts.Add(Face);
					}
				}
			}
		}

		JOULE_LOG(Display, Adaptive, "Insulated %d leaf(s) (boxed out of weld + quadrature) for %d off-grid cut segment(s)",
			InsulatedCount, static_cast<int32>(Topology.OffGridSegments().size()));
	}

	const FCutSet& CutSet = CollarCuts;
	const double FineWidth = RootWidth / static_cast<double>(1 << FineDepth);

	const std::vector<std::vector<int32>> LeafTris = BuildLeafTris(FaceCount, LeafCount, TriCentroids, CellLeaf,
		PMin, FineWidth, FineDepth);

	const std::vector<std::vector<int32>> LeafSurfaceTris = Settings.Lattice.bWeldConnectivity
		? BuildLeafSurfaceTris(VRest, F, FaceCount, Leaves, CellLeaf, PMin, RootWidth, FineWidth, FineDepth)
		: std::vector<std::vector<int32>>(LeafCount);

	const FWeldContext Weld{Ctx, Mesh, VRest, F, CellLeaf, CutSet, LeafTris, LeafSurfaceTris, PMin, FineWidth, FineDepth};

	// Finest-grid integer coords per node.
	std::vector<std::array<int32, 3>> NodeCoords;

	// Leaves incident to each node's component.
	std::vector<std::vector<int32>> NodeLeaves;

	int32 ConnectivitySplits = 0;
	WeldCornerSlots(Weld, LeafCount, Leaves, NodeCoords, NodeLeaves, ConnectivitySplits);
	if (Settings.Lattice.bWeldConnectivity)
	{
		JOULE_LOG(Display, Adaptive, "Connectivity weld: %d corner(s) meet unconnected surface pieces and keep them on separate slots", ConnectivitySplits);
	}

	const int32 SlotCount = static_cast<int32>(NodeCoords.size());
	TimeWeld = FClock::now();

	std::vector<FProlongRow> RawRows(SlotCount);
	std::vector<char> IsMaster(SlotCount, 1);

	ClassifyHangingNodes(SlotCount, FineDepth, NodeCoords, NodeLeaves, Leaves, RawRows, IsMaster);

	// Resolve to true masters (transitive), compact master ids, build P.
	std::vector<int32> MasterIds(SlotCount, -1);
	int32 MasterCount = 0;

	FProlongation Prolong = BuildProlongation(SlotCount, RawRows, IsMaster, MasterIds, MasterCount);

	LogCouplingDiagnostics(CutSet, Res, SlotCount, MasterCount);

	TimeProlong = FClock::now();

	// Assemble the output operators.
	FAdaptiveGrid Out;
	Out.PMin = PMin;
	Out.Scale = Scale;
	Out.NumSlots = SlotCount;
	Out.NumMasters = MasterCount;
	Out.Prolong = std::move(Prolong);

	FillSlotPositions(Out, PMin, RootWidth, FineDepth, SlotCount, MasterCount, NodeCoords, MasterIds);

	FillLeafBoxes(Out, PMin, RootWidth, LeafCount, FineDepth, Leaves);

	FillVertexBinding(Out, VRest, PMin, RootWidth, VertCount, Leaves, VertLeaf);

	// Off-grid insulation, spring side: a vertex reading an insulated leaf drops its W row (the
	// consumers treat an empty row as no spring, not a zero-target one).
	if (!LeafInsulated.empty())
	{
		Out.VertLive.assign(VertCount, 1);
		for (int32 Vert = 0; Vert < VertCount; ++Vert)
		{
			if (LeafInsulated[VertLeaf[Vert]])
			{
				Out.VertLive[Vert] = 0;
			}
		}

		for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
		{
			if (LeafInsulated[Leaf])
			{
				Out.InsulatedLeaves.push_back(Leaf);
			}
		}
	}

	AllocateElementOperators(Out, ElemCount, Scale);
	Out.SurfaceElemCount = SurfaceElemCount;

	for (int32 Elem = 0; Elem < ElemCount; ++Elem)
	{
		const FFieldSample& Sample = Samples[Elem];
		const int32 Tri = Sample.Tri;
		Out.ElemTri(Elem) = Tri;

		for (int32 k = 0; k < 3; ++k)
		{
			Out.ElemPos(Elem, k) = Sample.Pos(k);
		}

		const Vec3 P = ElemPoints[Elem];
		const FLeaf& Leaf = Leaves[ElemLeaf[Elem]];
		Vec3 LeafLo;
		Vec3 LeafHi;
		CellBox(PMin, RootWidth, Leaf.Depth, Leaf.I, LeafLo, LeafHi);
		const Vec3 Width = (LeafHi - LeafLo).cwiseMax(1e-30);

		Vec3 Frac;
		for (int32 k = 0; k < 3; ++k)
		{
			Frac(k) = std::min(1.0, std::max(0.0, (P(k) - LeafLo(k)) / Width(k)));
		}

		Out.ElemFrac.row(Elem) = Frac.transpose();
		Out.ElemBary.row(Elem) = Sample.Bary.transpose();

		Mat38 G;
		GmatUnit(Frac(0), Frac(1), Frac(2), G);

		for (int32 Row = 0; Row < 3; ++Row)
		{
			// Global-logical (a uniform tree matches BuildCache).
			G.row(Row) /= (Width(Row) * Scale);
		}

		Out.GMat[Elem] = G;

		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			Out.CornerIdx(Elem, Corner) = Leaf.Corner[Corner];
		}

		const Vec3 Edge0 = (VRest.row(F(Tri, 1)) - VRest.row(F(Tri, 0))).transpose();
		const Vec3 Edge1 = (VRest.row(F(Tri, 2)) - VRest.row(F(Tri, 0))).transpose();
		const Vec3 Normal = Edge0.cross(Edge1);
		const double NormalLen = Normal.norm();

		Out.Area(Elem) = (ElemCount == FaceCount) ? 0.5 * NormalLen : Sample.Area;
		Out.Nu.row(Elem) = (Normal / NormalLen).transpose();
	}

	if (!LeafInsulated.empty())
	{
		for (int32 Elem = 0; Elem < ElemCount; ++Elem)
		{
			if (LeafInsulated[ElemLeaf[Elem]])
			{
				Out.Area(Elem) = 0.0;
			}
		}
	}

	const FLipAudit Lips = AuditLipSeparation(Topology, VRest, VertCount, VertLeaf, Out);

	LogQuadratureDiagnostics(Out, FaceCount, Settings.Lattice.FieldSamplesTotal, OverrideReadCount, OverrideNoTriCount,
		Lips, StrandedCount, VertCount, ElemCount, UnrescuedCount);

	const FClock::time_point TimeEnd = FClock::now();
	JOULE_LOG(Display, Adaptive, "Timing: weld %.1f ms | prolong %.1f | assemble %.1f | total %.1f (tree: shared lattice)",
		JOULE::MsBetween(TimeStart, TimeWeld), JOULE::MsBetween(TimeWeld, TimeProlong), JOULE::MsBetween(TimeProlong, TimeEnd),
		JOULE::MsBetween(TimeStart, TimeEnd));

	return Out;
}
