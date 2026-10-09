// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/ClosestPoint.h"
#include "JOULECore/Internal/JOULE/Voxel/FieldSamples.h"
#include "JOULECore/Internal/JOULE/Voxel/LatticeCore.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <limits>
#include <random>
#include <unordered_map>
#include <vector>

namespace JOULE
{
	inline constexpr int32 GLeafQuadratureSeed = 12345;
	inline constexpr uint64 GLeafQuadratureSeedMix = 0x9E3779B97F4A7C15ull;
	inline constexpr int32 GLeafQuadratureRootDepth = 0;
	inline constexpr int32 GLeafQuadratureChildren = 8;
	inline constexpr int32 GLeafQuadratureCorners = 8;
	inline constexpr int32 GLeafQuadratureTriChunk = 512;

	struct FLeafQuadraturePolygon
	{
		/** Source triangle */
		int32 Tri = -1;

		/** Clipped polygon area */
		double Area = 0.0;

		/** Clipped polygon vertices, in winding order */
		std::vector<Vec3> Verts;
	};

	struct FLeafPolygonHit
	{
		/** Leaf the piece lies in */
		int32 Leaf = -1;

		/** Triangle piece clipped to that leaf */
		FLeafQuadraturePolygon Piece;
	};

	struct FLeafSurface
	{
		/** Per leaf, the surface area clipped to its box */
		std::vector<double> Area;

		/** Per leaf, the triangle pieces clipped to its box */
		std::vector<std::vector<FLeafQuadraturePolygon>> Polys;

		/** Per leaf, the surface samples it holds */
		std::vector<int32> Count;
	};

	struct FLeafQuadratureStats
	{
		/** Leaves the surface actually crosses */
		int32 SurfaceLeaves = 0;

		/** Surface leaves below the floor before the top-up */
		int32 LeavesBelowFloor = 0;

		/** Samples added by the top-up */
		int32 Added = 0;

		/** Clipped surface area summed over the leaves */
		double ClippedArea = 0.0;
	};

	struct FVolumeQuadratureStats
	{
		/** Leaf corners the surface samples barely weight */
		int32 Corners = 0;

		/** Leaves that received a volume sample */
		int32 Leaves = 0;

		/** Volume samples added */
		int32 Added = 0;
	};

	inline void ClipPolygonToHalfSpace(const std::vector<Vec3>& In, int32 Axis, double Value, bool bKeepAbove, std::vector<Vec3>& Out)
	{
		Out.clear();
		const int32 Count = static_cast<int32>(In.size());
		for (int32 i = 0; i < Count; ++i)
		{
			const Vec3& A = In[i];
			const Vec3& B = In[(i + 1) % Count];
			const bool bInA = bKeepAbove ? A(Axis) >= Value : A(Axis) <= Value;
			const bool bInB = bKeepAbove ? B(Axis) >= Value : B(Axis) <= Value;
			if (bInA)
			{
				Out.push_back(A);
			}

			if (bInA != bInB)
			{
				const double T = (Value - A(Axis)) / (B(Axis) - A(Axis));
				Out.push_back(A + (B - A) * T);
			}
		}
	}

	inline double PolygonArea(const std::vector<Vec3>& Verts)
	{
		double Area = 0.0;
		for (int32 i = 1; i + 1 < static_cast<int32>(Verts.size()); ++i)
		{
			Area += 0.5 * (Verts[i] - Verts[0]).cross(Verts[i + 1] - Verts[0]).norm();
		}

		return Area;
	}

	inline double ClipTriangleToBox(const Vec3& A, const Vec3& B, const Vec3& C, const Vec3& Lo, const Vec3& Hi, std::vector<Vec3>& OutPoly)
	{
		std::vector<Vec3> Work = {A, B, C};
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			ClipPolygonToHalfSpace(Work, Axis, Lo(Axis), true, OutPoly);
			if (OutPoly.size() < 3)
			{
				OutPoly.clear();
				return 0.0;
			}

			ClipPolygonToHalfSpace(OutPoly, Axis, Hi(Axis), false, Work);
			if (Work.size() < 3)
			{
				OutPoly.clear();
				return 0.0;
			}
		}

		OutPoly = Work;

		return PolygonArea(OutPoly);
	}

	inline void CollectLeavesOverBox(const std::unordered_map<uint64, int32>& CellLeaf, int32 DeepestLeaf, const Vec3& PMin, double RootWidth,
	                                 int32 Depth, const int32 Cell[3], const Vec3& BoxLo, const Vec3& BoxHi, std::vector<int32>& OutLeaves)
	{
		Vec3 Lo;
		Vec3 Hi;
		CellBox(PMin, RootWidth, Depth, Cell, Lo, Hi);
		for (int32 k = 0; k < 3; ++k)
		{
			if (Hi(k) < BoxLo(k) || Lo(k) > BoxHi(k))
			{
				return;
			}
		}

		const auto Found = CellLeaf.find(CellKey(Depth, Cell[0], Cell[1], Cell[2]));
		if (Found != CellLeaf.end())
		{
			OutLeaves.push_back(Found->second);
			return;
		}

		if (Depth >= DeepestLeaf)
		{
			return;
		}

		for (int32 Child = 0; Child < GLeafQuadratureChildren; ++Child)
		{
			const int32 ChildCell[3] = {2 * Cell[0] + ((Child >> 2) & 1), 2 * Cell[1] + ((Child >> 1) & 1), 2 * Cell[2] + (Child & 1)};
			CollectLeavesOverBox(CellLeaf, DeepestLeaf, PMin, RootWidth, Depth + 1, ChildCell, BoxLo, BoxHi, OutLeaves);
		}
	}

	inline Vec3 BarycentricOf(const Vec3& P, const Vec3& A, const Vec3& B, const Vec3& C)
	{
		const Vec3 E0 = B - A;
		const Vec3 E1 = C - A;
		const Vec3 D = P - A;
		const double D00 = E0.dot(E0);
		const double D01 = E0.dot(E1);
		const double D11 = E1.dot(E1);
		const double D20 = D.dot(E0);
		const double D21 = D.dot(E1);
		const double Det = D00 * D11 - D01 * D01;
		if (Det <= 0.0)
		{
			return Vec3(1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0);
		}

		const double V = (D11 * D20 - D01 * D21) / Det;
		const double W = (D00 * D21 - D01 * D20) / Det;

		return Vec3(1.0 - V - W, V, W);
	}

	inline int32 PickFanTriangle(const std::vector<Vec3>& Verts, double Pick)
	{
		double Acc = 0.0;
		for (int32 i = 1; i + 1 < static_cast<int32>(Verts.size()); ++i)
		{
			Acc += 0.5 * (Verts[i] - Verts[0]).cross(Verts[i + 1] - Verts[0]).norm();
			if (Acc >= Pick)
			{
				return i;
			}
		}

		return static_cast<int32>(Verts.size()) - 2;
	}

	inline void ClipTriangleToLeaves(const MatX& VRest, const MatXi& F, int32 Tri, const std::vector<FLeaf>& Leaves,
	                                 const std::unordered_map<uint64, int32>& CellLeaf, int32 DeepestLeaf, const Vec3& PMin, double RootWidth,
	                                 std::vector<int32>& Overlapping, std::vector<Vec3>& Poly, std::vector<FLeafPolygonHit>& OutHits)
	{
		const int32 RootCell[3] = {0, 0, 0};
		const Vec3 A = VRest.row(F(Tri, 0)).transpose();
		const Vec3 B = VRest.row(F(Tri, 1)).transpose();
		const Vec3 C = VRest.row(F(Tri, 2)).transpose();
		const Vec3 BoxLo = A.cwiseMin(B).cwiseMin(C);
		const Vec3 BoxHi = A.cwiseMax(B).cwiseMax(C);

		Overlapping.clear();
		CollectLeavesOverBox(CellLeaf, DeepestLeaf, PMin, RootWidth, GLeafQuadratureRootDepth, RootCell, BoxLo, BoxHi, Overlapping);
		for (int32 Leaf : Overlapping)
		{
			Vec3 Lo;
			Vec3 Hi;
			CellBox(PMin, RootWidth, Leaves[Leaf].Depth, Leaves[Leaf].I, Lo, Hi);
			const double Area = ClipTriangleToBox(A, B, C, Lo, Hi, Poly);
			if (Area <= 0.0)
			{
				continue;
			}

			FLeafPolygonHit Hit;
			Hit.Leaf = Leaf;
			Hit.Piece.Tri = Tri;
			Hit.Piece.Area = Area;
			Hit.Piece.Verts = Poly;
			OutHits.push_back(std::move(Hit));
		}
	}

	inline FLeafSurface ClipSurfaceToLeaves(const MatX& VRest, const MatXi& F, const std::vector<FLeaf>& Leaves,
	                                        const std::unordered_map<uint64, int32>& CellLeaf, int32 DeepestLeaf, const Vec3& PMin, double RootWidth)
	{
		const int32 LeafCount = static_cast<int32>(Leaves.size());
		const int32 FaceCount = static_cast<int32>(F.rows());

		FLeafSurface Out;
		Out.Area.assign(LeafCount, 0.0);
		Out.Polys.resize(LeafCount);
		Out.Count.assign(LeafCount, 0);

		// Exact surface area per leaf from the triangles clipped to the leaf boxes, a chunk of triangles per task
		const int32 ChunkCount = (FaceCount + GLeafQuadratureTriChunk - 1) / GLeafQuadratureTriChunk;
		std::vector<std::vector<FLeafPolygonHit>> ChunkHits(ChunkCount);

		ParallelFor(ChunkCount, [&VRest, &F, &Leaves, &CellLeaf, DeepestLeaf, &PMin, RootWidth, FaceCount, &ChunkHits](int32 Chunk)
		{
			std::vector<int32> Overlapping;
			std::vector<Vec3> Poly;
			const int32 End = std::min(FaceCount, (Chunk + 1) * GLeafQuadratureTriChunk);
			for (int32 Tri = Chunk * GLeafQuadratureTriChunk; Tri < End; ++Tri)
			{
				ClipTriangleToLeaves(VRest, F, Tri, Leaves, CellLeaf, DeepestLeaf, PMin, RootWidth, Overlapping, Poly, ChunkHits[Chunk]);
			}
		});

		// Pieces and areas land in triangle order, as the serial sweep produced them
		for (std::vector<FLeafPolygonHit>& Hits : ChunkHits)
		{
			for (FLeafPolygonHit& Hit : Hits)
			{
				Out.Area[Hit.Leaf] += Hit.Piece.Area;
				Out.Polys[Hit.Leaf].push_back(std::move(Hit.Piece));
			}
		}

		return Out;
	}

	inline FLeafQuadratureStats TopUpLeafQuadrature(const MatX& VRest, const MatXi& F, const std::vector<FLeaf>& Leaves, FLeafSurface& Surface,
	                                                int32 Floor, int32 Seed, std::vector<FFieldSample>& Samples, std::vector<int32>& ElemLeaf, std::vector<Vec3>& ElemPoints)
	{
		FLeafQuadratureStats Stats;
		const int32 LeafCount = static_cast<int32>(Leaves.size());

		for (int32 Leaf : ElemLeaf)
		{
			++Surface.Count[Leaf];
		}

		// Top up every surface leaf below the floor with points uniform over its clipped surface
		std::uniform_real_distribution<double> Uniform(0.0, 1.0);
		for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
		{
			if (Surface.Area[Leaf] <= 0.0)
			{
				continue;
			}

			++Stats.SurfaceLeaves;
			Stats.ClippedArea += Surface.Area[Leaf];
			if (Surface.Count[Leaf] >= Floor)
			{
				continue;
			}

			++Stats.LeavesBelowFloor;
			const uint64 Key = CellKey(Leaves[Leaf].Depth, Leaves[Leaf].I[0], Leaves[Leaf].I[1], Leaves[Leaf].I[2]);
			std::mt19937_64 Rng(static_cast<uint64>(Seed) ^ (Key * GLeafQuadratureSeedMix));
			while (Surface.Count[Leaf] < Floor)
			{
				const double PickPoly = Uniform(Rng) * Surface.Area[Leaf];
				double Acc = 0.0;
				int32 Chosen = static_cast<int32>(Surface.Polys[Leaf].size()) - 1;
				for (int32 i = 0; i < static_cast<int32>(Surface.Polys[Leaf].size()); ++i)
				{
					Acc += Surface.Polys[Leaf][i].Area;
					if (Acc >= PickPoly)
					{
						Chosen = i;
						break;
					}
				}

				const FLeafQuadraturePolygon& Piece = Surface.Polys[Leaf][Chosen];
				const int32 Fan = PickFanTriangle(Piece.Verts, Uniform(Rng) * Piece.Area);
				Vec3 Bary;
				UniformBarycentric(Uniform(Rng), Uniform(Rng), Bary);
				const Vec3 P = Bary(0) * Piece.Verts[0] + Bary(1) * Piece.Verts[Fan] + Bary(2) * Piece.Verts[Fan + 1];

				FFieldSample Sample;
				Sample.Tri = Piece.Tri;
				Sample.Pos = P;
				Sample.Bary = BarycentricOf(P, VRest.row(F(Piece.Tri, 0)).transpose(), VRest.row(F(Piece.Tri, 1)).transpose(), VRest.row(F(Piece.Tri, 2)).transpose());
				Samples.push_back(Sample);
				ElemLeaf.push_back(Leaf);
				ElemPoints.push_back(P);
				++Surface.Count[Leaf];
				++Stats.Added;
			}
		}

		// Per-leaf stratified weights: every sample in a leaf carries the leaf's clipped area over its count
		for (int32 Elem = 0; Elem < static_cast<int32>(Samples.size()); ++Elem)
		{
			const int32 Leaf = ElemLeaf[Elem];
			if (Surface.Area[Leaf] > 0.0)
			{
				Samples[Elem].Area = Surface.Area[Leaf] / static_cast<double>(Surface.Count[Leaf]);
			}
		}

		return Stats;
	}

	inline double CornerWeightAt(int32 Corner, const Vec3& Frac)
	{
		const double Wx = ((Corner >> 2) & 1) ? Frac.x() : 1.0 - Frac.x();
		const double Wy = ((Corner >> 1) & 1) ? Frac.y() : 1.0 - Frac.y();
		const double Wz = (Corner & 1) ? Frac.z() : 1.0 - Frac.z();

		return Wx * Wy * Wz;
	}

	inline bool ClosestOnLeafSurface(const MatX& VRest, const MatXi& F, const std::vector<FLeafQuadraturePolygon>& Polys, const Vec3& P, int32& OutTri, Vec3& OutBary)
	{
		double BestDistance2 = std::numeric_limits<double>::max();
		OutTri = -1;

		// The nearest point over the leaf's clipped pieces, fan-triangulated; its barycentrics on the source triangle
		for (const FLeafQuadraturePolygon& Piece : Polys)
		{
			for (int32 i = 1; i + 1 < static_cast<int32>(Piece.Verts.size()); ++i)
			{
				Vec3 Foot;
				Vec3 Bary;
				ClosestOnTriangle(P, Piece.Verts[0], Piece.Verts[i], Piece.Verts[i + 1], Foot, Bary);
				const double Distance2 = (Foot - P).squaredNorm();
				if (Distance2 < BestDistance2)
				{
					BestDistance2 = Distance2;
					OutTri = Piece.Tri;
					OutBary = BarycentricOf(Foot, VRest.row(F(Piece.Tri, 0)).transpose(), VRest.row(F(Piece.Tri, 1)).transpose(), VRest.row(F(Piece.Tri, 2)).transpose());
				}
			}
		}

		return OutTri >= 0;
	}

	inline FVolumeQuadratureStats AddVolumeQuadrature(const MatX& VRest, const MatXi& F, const std::vector<FLeaf>& Leaves, const FLeafSurface& Surface,
	                                                  const Vec3& PMin, double RootWidth, double Weight, double CornerWeight, double Inset,
	                                                  std::vector<FFieldSample>& Samples, std::vector<int32>& ElemLeaf, std::vector<Vec3>& ElemPoints)
	{
		FVolumeQuadratureStats Stats;
		const int32 LeafCount = static_cast<int32>(Leaves.size());
		const int32 SurfaceElems = static_cast<int32>(Samples.size());

		std::vector<std::vector<int32>> LeafElems(LeafCount);
		for (int32 Elem = 0; Elem < SurfaceElems; ++Elem)
		{
			LeafElems[ElemLeaf[Elem]].push_back(Elem);
		}

		// A corner the surface samples barely weight is one the energy barely sees, so a sample stands in for it
		// inside the leaf, off the surface, carrying the nearest surface point's triangle: the energy then asks the
		// field there for the surface's tangential map and no change along its normal, the projection the field is
		// to hold off the surface
		for (int32 Leaf = 0; Leaf < LeafCount; ++Leaf)
		{
			if (Surface.Area[Leaf] <= 0.0 || Surface.Count[Leaf] == 0)
			{
				continue;
			}

			Vec3 Lo;
			Vec3 Hi;
			CellBox(PMin, RootWidth, Leaves[Leaf].Depth, Leaves[Leaf].I, Lo, Hi);
			const Vec3 Width = (Hi - Lo).cwiseMax(1e-30);
			const double SampleArea = Weight * Surface.Area[Leaf] / static_cast<double>(Surface.Count[Leaf]);
			bool bLeafAdded = false;

			for (int32 Corner = 0; Corner < GLeafQuadratureCorners; ++Corner)
			{
				double Largest = 0.0;
				for (const int32 Elem : LeafElems[Leaf])
				{
					const Vec3 Frac = ((ElemPoints[Elem] - Lo).cwiseQuotient(Width)).cwiseMax(0.0).cwiseMin(1.0);
					Largest = std::max(Largest, CornerWeightAt(Corner, Frac));
				}
				if (Largest >= CornerWeight)
				{
					continue;
				}
				++Stats.Corners;

				const Vec3 Frac(((Corner >> 2) & 1) ? 1.0 - Inset : Inset,
				                ((Corner >> 1) & 1) ? 1.0 - Inset : Inset,
				                (Corner & 1) ? 1.0 - Inset : Inset);
				const Vec3 P = Lo + Frac.cwiseProduct(Width);

				FFieldSample Sample;
				if (!ClosestOnLeafSurface(VRest, F, Surface.Polys[Leaf], P, Sample.Tri, Sample.Bary))
				{
					continue;
				}

				Sample.Pos = P;
				Sample.Area = SampleArea;
				Samples.push_back(Sample);
				ElemLeaf.push_back(Leaf);
				ElemPoints.push_back(P);
				++Stats.Added;
				bLeafAdded = true;
			}

			Stats.Leaves += bLeafAdded ? 1 : 0;
		}

		return Stats;
	}
}
