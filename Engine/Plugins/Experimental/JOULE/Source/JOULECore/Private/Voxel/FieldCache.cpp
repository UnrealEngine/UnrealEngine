// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Internal/JOULE/Voxel/FieldCache.h"
#include "JOULECore/Internal/JOULE/Core/ClosestPoint.h"
#include "JOULECore/Internal/JOULE/Core/Grid.h"
#include "JOULECore/Internal/JOULE/Voxel/AdaptiveGrid.h"
#include "JOULE/Core/JouleConfig.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <utility>
#include <vector>

static int64 FindSlotRoot(std::vector<int64>& Parent, int64 Slot)
{
	int64 Root = Slot;
	while (Parent[Root] != Root)
	{
		Root = Parent[Root];
	}

	while (Parent[Slot] != Root)
	{
		const int64 Next = Parent[Slot];
		Parent[Slot] = Root;
		Slot = Next;
	}

	return Root;
}

static void UnionSlots(std::vector<int64>& Parent, int64 SlotA, int64 SlotB)
{
	const int64 RootA = FindSlotRoot(Parent, SlotA);
	const int64 RootB = FindSlotRoot(Parent, SlotB);

	if (RootA != RootB)
	{
		Parent[RootA] = RootB;
	}
}

static int64 FlatVoxel(int32 i, int32 j, int32 k, int32 Res)
{
	return (static_cast<int64>(i) * Res + j) * Res + k;
}

int32 JOULE::SlotDofs(int32 Res, const std::set<FUniformFace>& Cuts,
               const std::vector<const VecXi*>& VfPts, std::vector<MatXi>& DofOut)
{
	const int64 SlotCount = static_cast<int64>(Res) * Res * Res * 8;
	std::vector<int64> Parent(SlotCount);
	for (int64 i = 0; i < SlotCount; ++i)
	{
		Parent[i] = i;
	}

	for (int32 i = 0; i < Res; ++i)
	{
		for (int32 j = 0; j < Res; ++j)
		{
			for (int32 k = 0; k < Res; ++k)
			{
				const int64 Vf = FlatVoxel(i, j, k, Res);

				if (i + 1 < Res && Cuts.count({Vf, 0}) == 0)
				{
					// +x: a=1 corners weld to the neighbour's a=0.
					const int64 Neighbor = FlatVoxel(i + 1, j, k, Res);
					for (int32 b = 0; b < 2; ++b)
					{
						for (int32 c = 0; c < 2; ++c)
						{
							UnionSlots(Parent, Vf * 8 + 4 + b * 2 + c, Neighbor * 8 + b * 2 + c);
						}
					}
				}

				if (j + 1 < Res && Cuts.count({Vf, 1}) == 0)
				{
					// +y: b=1 corners weld to the neighbour's b=0.
					const int64 Neighbor = FlatVoxel(i, j + 1, k, Res);
					for (int32 a = 0; a < 2; ++a)
					{
						for (int32 c = 0; c < 2; ++c)
						{
							UnionSlots(Parent, Vf * 8 + a * 4 + 2 + c, Neighbor * 8 + a * 4 + c);
						}
					}
				}

				if (k + 1 < Res && Cuts.count({Vf, 2}) == 0)
				{
					// +z: c=1 corners weld to the neighbour's c=0.
					const int64 Neighbor = FlatVoxel(i, j, k + 1, Res);
					for (int32 a = 0; a < 2; ++a)
					{
						for (int32 b = 0; b < 2; ++b)
						{
							UnionSlots(Parent, Vf * 8 + a * 4 + b * 2 + 1, Neighbor * 8 + a * 4 + b * 2);
						}
					}
				}
			}
		}
	}

	std::vector<int64> DofMap(SlotCount, -1);
	int64 DofCount = 0;
	DofOut.clear();

	for (const VecXi* PointSet : VfPts)
	{
		for (int32 Point = 0; Point < PointSet->size(); ++Point)
		{
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				const int64 Root = FindSlotRoot(Parent, static_cast<int64>((*PointSet)(Point)) * 8 + Corner);
				if (DofMap[Root] < 0)
				{
					DofMap[Root] = DofCount++;
				}
			}
		}
	}

	for (const VecXi* PointSet : VfPts)
	{
		MatXi Dof(PointSet->size(), 8);
		for (int32 Point = 0; Point < PointSet->size(); ++Point)
		{
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				Dof(Point, Corner) = static_cast<int32>(DofMap[FindSlotRoot(Parent, static_cast<int64>((*PointSet)(Point)) * 8 + Corner)]);
			}
		}

		DofOut.push_back(std::move(Dof));
	}

	return static_cast<int32>(DofCount);
}

static std::shared_ptr<JOULE::FJouleCache> BuildCache(JOULE::FMesh& Mesh)
{
	const int32 Res       = Mesh.Field.Res;
	const JOULE::MatX& VRest     = Mesh.VRest;
	const JOULE::MatXi& F        = Mesh.F;
	const int32 VertCount = Mesh.NumVerts();
	const int32 FaceCount = Mesh.NumFaces();

	JOULE::FAdaptiveGrid Adaptive = JOULE::BuildAdaptiveGrid(Mesh);

	const JOULE::FVoxelGrid Grid{Adaptive.PMin, Adaptive.Scale, Res};
	const JOULE::Vec3 PMin    = Grid.PMin;
	const double Scale = Grid.Scale;

	JOULE::MatXi SampleCell(FaceCount, 3);
	JOULE::VecXi SampleFlat(FaceCount);
	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		const JOULE::Vec3 Centroid = (VRest.row(F(Tri, 0)) + VRest.row(F(Tri, 1)) + VRest.row(F(Tri, 2))).transpose() / 3.0;
		const JOULE::Vec3 Q = (Centroid - PMin) * Scale;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			SampleCell(Tri, Axis) = Grid.ClampCell(static_cast<int32>(std::floor(Q(Axis))));
		}

		SampleFlat(Tri) = (SampleCell(Tri, 0) * Res + SampleCell(Tri, 1)) * Res + SampleCell(Tri, 2);
	}

	std::shared_ptr<JOULE::FJouleCache> Cache = std::make_shared<JOULE::FJouleCache>();

	Cache->Lattice = Mesh.Field.Lattice;
	Cache->Res = Res;
	Cache->Coupling.NumDof = Adaptive.NumSlots;
	Cache->Coupling.NumMasters = Adaptive.NumMasters;
	Cache->NumVerts = VertCount;
	Cache->NumFaces = FaceCount;

	Cache->Coupling.Prolong = std::move(Adaptive.Prolong);
	Cache->Coupling.LeafBox = std::move(Adaptive.LeafBox);
	Cache->Coupling.LeafDepth = std::move(Adaptive.LeafDepth);
	Cache->Coupling.LeafI = std::move(Adaptive.LeafI);
	Cache->Coupling.LatticeDepth = Adaptive.LatticeDepth;

	Cache->Viz.LeafCorner = std::move(Adaptive.LeafCorner);
	Cache->Viz.SlotPos = std::move(Adaptive.SlotPos);
	Cache->Viz.InsulatedLeaves = std::move(Adaptive.InsulatedLeaves);

	Cache->Binding.NumElems = Adaptive.NumElems;
	Cache->Binding.ElemTri = std::move(Adaptive.ElemTri);
	Cache->Viz.ElemPos = std::move(Adaptive.ElemPos);
	Cache->Cuts = Mesh.Field.Cuts;
	Cache->Coupling.Scale = Adaptive.Scale;
	Cache->Coupling.PMin = Adaptive.PMin;
	Cache->Binding.CornerIdx = std::move(Adaptive.CornerIdx);
	Cache->Binding.GMat = std::move(Adaptive.GMat);
	Cache->Binding.FracVox = std::move(Adaptive.FracVert);
	Cache->Binding.VDof = std::move(Adaptive.VDof);
	Cache->Binding.VertLive = std::move(Adaptive.VertLive);
	Cache->Binding.Nu = std::move(Adaptive.Nu);
	Cache->Binding.Area = std::move(Adaptive.Area);
	Cache->Binding.R = std::move(Adaptive.R);
	Cache->Binding.Vc = std::move(SampleCell);
	Cache->Viz.VfSample = std::move(SampleFlat);

	return Cache;
}

void JOULE::FFieldState::Invalidate(EFieldInvalidate Reason)
{
	Cache.reset();

	UState = MatX();

	if (Reason == EFieldInvalidate::CutsWithRefine)
	{
		Lattice.reset();
	}
}

void JOULE::EnsureFieldStateful(FMesh& Mesh, FJouleCache& Cache)
{
	if (Cache.Fit.bBuilt)
	{
		return;
	}

	std::vector<Trip> WeightTriplets;
	WeightTriplets.reserve(static_cast<size_t>(Cache.NumVerts) * 8);

	for (int32 Vert = 0; Vert < Cache.NumVerts; ++Vert)
	{
		if (!Cache.Binding.VertLive.empty() && !Cache.Binding.VertLive[Vert])
		{
			continue;
		}

		int32 Corner = 0;
		for (int32 a = 0; a < 2; ++a)
		{
			for (int32 b = 0; b < 2; ++b)
			{
				for (int32 c = 0; c < 2; ++c)
				{
					const double Weight = (a ? Cache.Binding.FracVox(Vert, 0) : 1 - Cache.Binding.FracVox(Vert, 0))
					                    * (b ? Cache.Binding.FracVox(Vert, 1) : 1 - Cache.Binding.FracVox(Vert, 1))
					                    * (c ? Cache.Binding.FracVox(Vert, 2) : 1 - Cache.Binding.FracVox(Vert, 2));
					WeightTriplets.emplace_back(Vert, Cache.Binding.VDof(Vert, Corner), Weight);
					++Corner;
				}
			}
		}
	}

	SpMat WSlot(Cache.NumVerts, Cache.Coupling.NumDof);
	WSlot.setFromTriplets(WeightTriplets.begin(), WeightTriplets.end());

	{
		const FProlongation& P = Cache.Coupling.Prolong;
		std::vector<Trip> ProlongTriplets;
		ProlongTriplets.reserve(P.Master.size());

		for (int32 Slot = 0; Slot < P.NumSlots; ++Slot)
		{
			for (int32 k = P.RowPtr[Slot]; k < P.RowPtr[Slot + 1]; ++k)
			{
				ProlongTriplets.emplace_back(Slot, P.Master[k], P.Weight[k]);
			}
		}

		SpMat ProlongMat(P.NumSlots, P.NumMasters);
		ProlongMat.setFromTriplets(ProlongTriplets.begin(), ProlongTriplets.end());

		Cache.Fit.Wsp = (WSlot * ProlongMat).eval();
	}

	const int32 MasterCount = Cache.Coupling.NumMasters;
	const SpMat WtW         = (Cache.Fit.Wsp.transpose() * Cache.Fit.Wsp).eval();
	const double DiagMean   = WtW.diagonal().sum() / std::max(1, MasterCount);
	const double Eps        = 1e-6 * DiagMean;

	const double Lambda = BuildConfig(Mesh).Lattice.FieldFitLambda * DiagMean;

	std::vector<int32> Degree(MasterCount, 0);
	std::vector<Trip> LaplacianTriplets;

	for (int32 k = 0; k < WtW.outerSize(); ++k)
	{
		for (SpMat::InnerIterator It(WtW, k); It; ++It)
		{
			const int32 RowA = static_cast<int32>(It.row());
			const int32 ColB = static_cast<int32>(It.col());
			if (RowA != ColB)
			{
				LaplacianTriplets.emplace_back(RowA, ColB, -1.0);
				++Degree[RowA];
			}
		}
	}

	for (int32 a = 0; a < MasterCount; ++a)
	{
		LaplacianTriplets.emplace_back(a, a, static_cast<double>(Degree[a]));
	}

	SpMat Laplacian(MasterCount, MasterCount);
	Laplacian.setFromTriplets(LaplacianTriplets.begin(), LaplacianTriplets.end());

	SpMat Identity(MasterCount, MasterCount);
	Identity.setIdentity();

	Cache.Fit.A = (WtW + Lambda * Laplacian + Eps * Identity).eval();
	Cache.Fit.ADiagInv = Cache.Fit.A.diagonal().cwiseInverse();

	Mesh.Field.UState = MatX::Zero(MasterCount, 2);

	Cache.Fit.AChol.reset();
	Cache.Fit.bBuilt = true;
}

JOULE::FJouleCache& JOULE::GetCache(FMesh& Mesh)
{
	GetOrBuildLattice(Mesh);

	std::shared_ptr<FJouleCache>& Cache = Mesh.Field.Cache;
	if (!Cache || Cache->Res != Mesh.Field.Res || Cache->NumVerts != Mesh.NumVerts() || Cache->NumFaces != Mesh.NumFaces()
		|| Cache->Cuts != Mesh.Field.Cuts || Cache->Lattice != Mesh.Field.Lattice)
	{
		Cache = BuildCache(Mesh);
	}

	return *Cache;
}

int32 JOULE::GridRes(FMesh& Mesh)
{
	return GetOrBuildLattice(Mesh).Res;
}

double JOULE::GridScale(FMesh& Mesh)
{
	return GetOrBuildLattice(Mesh).Scale;
}

JOULE::Vec3 JOULE::GridPMin(FMesh& Mesh)
{
	return GetOrBuildLattice(Mesh).PMin;
}

const JOULE::MatXi& JOULE::SampleVc(FMesh& Mesh)
{
	return GetCache(Mesh).Binding.Vc;
}

const JOULE::MatXi& JOULE::LeafCoords(FMesh& Mesh)
{
	return GetCache(Mesh).Coupling.LeafI;
}

const JOULE::VecXi& JOULE::LeafDepths(FMesh& Mesh)
{
	return GetCache(Mesh).Coupling.LeafDepth;
}

int32 JOULE::LatticeDepth(FMesh& Mesh)
{
	return GetCache(Mesh).Coupling.LatticeDepth;
}
