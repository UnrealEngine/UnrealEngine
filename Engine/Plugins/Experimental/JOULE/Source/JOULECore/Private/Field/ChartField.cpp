// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Field/ChartField.h"
#include "JOULECore/Internal/JOULE/Core/Grid.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Field/AdaptiveGrid.h"
#include "JOULECore/Internal/JOULE/Field/JouleCache.h"
#include "JOULECore/Internal/JOULE/Lattice/FieldLattice.h"
#include "JOULECore/Internal/JOULE/Lattice/LatticeBuild.h"
#include "JOULECore/Internal/JOULE/Lattice/LatticeFrame.h"
#include "JOULECore/Internal/JOULE/Lattice/Prolongation.h"
#include "JOULECore/Internal/JOULE/Mesh/FieldTopology.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULE/Core/JouleConfig.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

static std::shared_ptr<JOULE::FJouleCache> BuildCache(const JOULE::FBuildContext& Ctx, const JOULE::FMesh& Mesh,
                                                      const JOULE::FFieldTopology& Topology,
                                                      const std::shared_ptr<const JOULE::FFieldLattice>& Lattice)
{
	const int32 Res       = Lattice->Res;
	const JOULE::MatX& VRest     = Mesh.VRest;
	const JOULE::MatXi& F        = Mesh.F;
	const int32 VertCount = Mesh.NumVerts();
	const int32 FaceCount = Mesh.NumFaces();

	JOULE::FAdaptiveGrid Adaptive = JOULE::BuildAdaptiveGrid(Ctx, Mesh, Topology, *Lattice);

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

	Cache->Lattice = Lattice;
	Cache->Res = Res;
	Cache->Key = JOULE::FCacheKey{Lattice.get(), Mesh.GeometryRevision, Topology.Revision()};
	Cache->Coupling.NumDof = Adaptive.NumSlots;
	Cache->Coupling.NumMasters = Adaptive.NumMasters;
	Cache->NumVerts = VertCount;
	Cache->NumFaces = FaceCount;

	Cache->Coupling.Prolong = std::move(Adaptive.Prolong);
	Cache->Coupling.LeafBox = std::move(Adaptive.LeafBox);
	Cache->Coupling.LeafDepth = std::move(Adaptive.LeafDepth);
	Cache->Coupling.LeafI = std::move(Adaptive.LeafI);
	Cache->Coupling.LeafCorner = std::move(Adaptive.LeafCorner);
	Cache->Coupling.LatticeDepth = Adaptive.LatticeDepth;

	Cache->Viz.SlotPos = std::move(Adaptive.SlotPos);
	Cache->Viz.InsulatedLeaves = std::move(Adaptive.InsulatedLeaves);

	Cache->Binding.NumElems = Adaptive.NumElems;
	Cache->Binding.ElemTri = std::move(Adaptive.ElemTri);
	Cache->Viz.ElemPos = std::move(Adaptive.ElemPos);
	Cache->Cuts = Topology.Cuts();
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
	Cache->Binding.SurfaceElemCount = Adaptive.SurfaceElemCount;
	Cache->Binding.ElemFrac = std::move(Adaptive.ElemFrac);
	Cache->Binding.ElemBary = std::move(Adaptive.ElemBary);

	// The map's gradient on an element's triangle is a fixed combination of its three vertex values
	Cache->Binding.ElemShapeGrad = JOULE::MatX::Zero(Adaptive.NumElems, 9);
	for (int32 Elem = 0; Elem < Adaptive.NumElems; ++Elem)
	{
		const int32 Tri = Cache->Binding.ElemTri(Elem);
		const JOULE::Vec3 P0 = VRest.row(F(Tri, 0)).transpose();
		const JOULE::Vec3 P1 = VRest.row(F(Tri, 1)).transpose();
		const JOULE::Vec3 P2 = VRest.row(F(Tri, 2)).transpose();
		const JOULE::Vec3 Cross = (P1 - P0).cross(P2 - P0);
		const double TwiceArea = Cross.norm();
		if (TwiceArea <= 0.0)
		{
			continue;
		}

		// In the field's gradient units, which the element operator takes per world length over the grid scale
		const JOULE::Vec3 Normal = Cross / TwiceArea;
		const JOULE::Vec3 G0 = Normal.cross(P2 - P1) / (TwiceArea * Scale);
		const JOULE::Vec3 G1 = Normal.cross(P0 - P2) / (TwiceArea * Scale);
		const JOULE::Vec3 G2 = Normal.cross(P1 - P0) / (TwiceArea * Scale);
		Cache->Binding.ElemShapeGrad.row(Elem) << G0.x(), G0.y(), G0.z(), G1.x(), G1.y(), G1.z(), G2.x(), G2.y(), G2.z();
	}
	Cache->Viz.VfSample = std::move(SampleFlat);

	return Cache;
}

void JOULE::FChartField::Invalidate(EFieldInvalidate Reason)
{
	if (Session.UState.rows() > 0)
	{
		JOULE_LOG(Display, Field, "Field state dropped: %d master(s), reason %d",
		          static_cast<int32>(Session.UState.rows()), static_cast<int32>(Reason));
	}

	CachePtr.reset();

	Session.UState = MatX();

	if (Reason == EFieldInvalidate::CutsWithRefine)
	{
		LatticePtr.reset();
	}
}

JOULE::FLatticeFrame JOULE::FChartField::ResolveFrame(const FBuildContext& Ctx, const FMesh& Mesh) const
{
	FLatticeFrame Resolved = Frame;
	if (Resolved.Res <= 0)
	{
		Resolved.Res = Ctx.Config.Run.Res;
	}

	if (!Resolved.bFrozen)
	{
		const FVoxelGrid Fit = FitVoxelGrid(Mesh.VRest, Resolved.Res);
		Resolved.PMin = Fit.PMin;
		Resolved.Scale = Fit.Scale;
	}

	return Resolved;
}

const JOULE::FFieldLattice& JOULE::FChartField::Lattice(const FBuildContext& Ctx, const FMesh& Mesh, const FFieldTopology& Topology)
{
	const FLatticeFrame Resolved = ResolveFrame(Ctx, Mesh);

	if (!LatticePtr || LatticePtr->Key != LatticeKeyOf(Ctx, Resolved.Res, Topology))
	{
		LatticePtr = BuildFieldLattice(Ctx, Mesh, Topology, Resolved, Carry);
	}

	// The frame of the last build is the chart's frame from here on
	Frame = Resolved;

	return *LatticePtr;
}

JOULE::FJouleCache& JOULE::FChartField::Cache(const FBuildContext& Ctx, const FMesh& Mesh, const FFieldTopology& Topology)
{
	Lattice(Ctx, Mesh, Topology);

	// A key mismatch rebuilds the cache alone; the session is the solver's to drop
	const FCacheKey Key{LatticePtr.get(), Mesh.GeometryRevision, Topology.Revision()};
	if (!CachePtr || CachePtr->Key != Key)
	{
		CachePtr = BuildCache(Ctx, Mesh, Topology, LatticePtr);
	}

	return *CachePtr;
}

void JOULE::EnsureFieldStateful(const FBuildContext& Ctx, FJouleCache& Cache, FFieldSession& Session)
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

	const double Lambda = Ctx.Config.Lattice.FieldFitLambda * DiagMean;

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

	Session.UState = MatX::Zero(MasterCount, 2);

	Cache.Fit.AChol.reset();
	Cache.Fit.bBuilt = true;
}
