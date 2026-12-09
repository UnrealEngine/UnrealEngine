// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Solve/Hoist.h"
#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "JOULECore/Internal/JOULE/Core/Cancel.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Cuts/SeamOpen.h"
#include "JOULECore/Internal/JOULE/Cuts/Slit.h"
#include "JOULECore/Internal/JOULE/Energy/SymmetricDirichlet.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Field/HoistIsland.h"
#include "JOULECore/Internal/JOULE/Field/JouleCache.h"
#include "JOULECore/Internal/JOULE/Lattice/LeafGraph.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Mesh/MeshQueries.h"
#include "JOULECore/Internal/JOULE/Mesh/SurfaceVerdict.h"
#include "JOULECore/Internal/JOULE/Solve/HoistCover.h"
#include "JOULECore/Internal/JOULE/Solve/LeafClip.h"
#include "JOULECore/Internal/JOULE/Solve/ScopeIds.h"
#include "JOULECore/Internal/JOULE/Solve/Selection.h"
#include "JOULECore/Internal/JOULE/Topology/Tutte.h"
#include "JOULECore/Internal/JOULE/Topology/TutteConditioning.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULE/Core/JouleConfig.h"
#include "HAL/Platform.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include <algorithm>
#include <cstddef>
#include <deque>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

static void EmitScopeEvent(JOULE::FVizSink* Inner, int Id, int Parent, int Depth, const std::string& Label, int Chart = -1)
{
	if (Inner)
	{
		Inner->Emit(JOULE::Events::Scope(Id, Parent, Depth, Label, Chart));
	}
}

static void EmitHoistOverlay(JOULE::FVizSink* Inner, int Scope, const JOULE::FMesh& Mesh, const std::vector<int>& ChildOfFace,
                             int NumChildren)
{
	if (Inner)
	{
		Inner->Emit(JOULE::Events::Hoisted(Scope, Mesh.V, Mesh.F, ChildOfFace, NumChildren));
	}
}

JOULE::FHoistResult JOULE::OptimizeWithHoist(
	const FBuildContext& Ctx, FChart& Chart, int32 MaxCuts,
	int32 GeomIter, int32 ProbeIters, double Thres,
	double WScaf, std::vector<FChart>* SeverOut, int32 SeverDepth,
	FVizSink* Rec, FSolveScope Sc)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::Hoist);
	FHoistResult Res;

	// Every event of this scope carries its id
	FDropDoneSink Filt(Rec);
	FScopeTagSink Tag(Ctx.Config.Hoist.bEnabled ? static_cast<FVizSink*>(&Filt) : Rec, Sc.Id);
	FVizSink* Inner = Rec ? &Tag : nullptr;

	// If disabled, just pass to slits
	if (!Ctx.Config.Hoist.bEnabled)
	{
		if (Rec && Sc.Id > 0)
		{
			Inner->Emit(Events::Scope(Sc.Id, Sc.Parent, Sc.Depth, Sc.Label, Sc.Chart));
		}

		Res.Main = OptimizeWithSlits(Ctx, Chart, MaxCuts, GeomIter, ProbeIters, Thres, WScaf, FSolveMode{}, SeverOut, SeverDepth, Inner);

		return Res;
	}

	EmitScopeEvent(Inner, Sc.Id, Sc.Parent, Sc.Depth, Sc.Label, Sc.Chart);

	// Optimize with slits
	Res.Main = OptimizeWithSlits(
		Ctx, Chart, MaxCuts, GeomIter, ProbeIters, Thres, WScaf,
		FSolveMode{}, SeverOut, SeverDepth, Inner
	);

	// A cancelled cut loop ends the chart here, before any hoist
	if (CancelRequested(Ctx))
	{
		return Res;
	}

	// If severed, let upstream handle it
	if (SeverOut && !SeverOut->empty())
	{
		return Res;
	}

	const FJOULEConfig& Settings = Ctx.Config;
	const double Gap = Settings.Hoist.Gap;
	const double Thr = Settings.Hoist.Thr;
	const int Floor  = Settings.Hoist.Floor;
	const int MaxD   = Settings.Hoist.Depth;
	const int Res0   = Chart.Field.ResolveFrame(Ctx, Chart.Mesh).Res;

	struct FWork
	{
		FChart Sub;
		int Depth;
		int Scope;
		int Chart;
	};

	std::deque<FWork> Queue;
	{
		FWork Seed;
		Seed.Sub = Chart.Copy();
		Seed.Depth = 0;
		Seed.Scope = Sc.Id;
		Seed.Chart = -1;

		Queue.push_back(std::move(Seed));
	}

	JOULE_LOG(Display, Hoist, "Start (GAP=%g THR=%g FLOOR=%d DEPTH=%d RES=%d)", Gap, Thr, Floor, MaxD, Res0);

	while (!Queue.empty())
	{
		if (CancelRequested(Ctx))
		{
			break;
		}

		FWork Cur = std::move(Queue.front());
		Queue.pop_front();

		FMesh& SubMesh = Cur.Sub.Mesh;
		VecX Sd = SD::EnergyPerElem(SubMesh, SubMesh.V);

		std::vector<int> ChildOfFace(SubMesh.NumFaces(), -1);
		int LocalChild = 0;

		// Perform a radial cover of the relevant cells to hoist
		const FJouleCache& SubCache = Cur.Sub.Cache(Ctx);
		std::set<int64> HoistedCells;
		std::vector<FCoverVolume> CellCover = RadialCoverCells(SubMesh, SubCache.Binding.Vc, Sd, Gap, Thr);
		const size_t NumClusters = CellCover.size();

		FLeafIndex LeafIdx;
		LeafIdx.Build(Ctx, Cur.Sub);

		FLeafGraph LeafG;
		LeafG = BuildLeafGraph(SubCache.Coupling.LeafI, SubCache.Coupling.LeafDepth, Cur.Sub.LatticeDepth(Ctx));

		std::map<int64, std::vector<int>> LeavesOfCell;
		LeafIdx.LeavesByCentreCell(LeavesOfCell);

		std::set<int> Occupied;
		std::set<int> HoistedLeaves;

		std::vector<int> Cand;
		std::vector<Vec3> Poly;

		// Build occupied set
		for (int Tri = 0; Tri < SubMesh.NumFaces(); ++Tri)
		{
			const Vec3 A = SubMesh.VRest.row(SubMesh.F(Tri, 0)).transpose();
			const Vec3 B = SubMesh.VRest.row(SubMesh.F(Tri, 1)).transpose();
			const Vec3 C = SubMesh.VRest.row(SubMesh.F(Tri, 2)).transpose();

			Vec3 Mn;
			Vec3 Mx;
			for (int d = 0; d < 3; ++d)
			{
				Mn(d) = std::min({ A(d), B(d), C(d) });
				Mx(d) = std::max({ A(d), B(d), C(d) });
			}
			LeafIdx.Candidates(Mn, Mx, Cand);

			for (int Leaf : Cand)
			{
				if (Occupied.find(Leaf) != Occupied.end())
				{
					continue;
				}

				const Vec3 Lo((*LeafIdx.Box)(Leaf, 0), (*LeafIdx.Box)(Leaf, 1), (*LeafIdx.Box)(Leaf, 2));
				const Vec3 Hi((*LeafIdx.Box)(Leaf, 3), (*LeafIdx.Box)(Leaf, 4), (*LeafIdx.Box)(Leaf, 5));

				Poly.clear();
				Geometry::ClipTriangleToVoxel(A, B, C, Lo, Hi, Poly);

				if (Poly.size() >= 3)
				{
					Occupied.insert(Leaf);
				}
			}
		}

		JOULE_LOG(Display, Hoist, "Leaf lattice: %d leaf/leaves (%d carry surface), %d contact(s), lattice depth %d",
			LeafIdx.NumLeaves(), static_cast<int>(Occupied.size()), static_cast<int>(LeafG.Contacts.size()), Cur.Sub.LatticeDepth(Ctx));

		// Hoist per cluster
		for (size_t Ci = 0; Ci < NumClusters; ++Ci)
		{
			if (CancelRequested(Ctx))
			{
				break;
			}

			std::set<int64> Cells;
			std::vector<int> RegionFaces;
			FLeafSplit LeafIsland;
			std::set<int> Region;

			Cells = LargestCellCC(CellCover[Ci].Cells);
			if (Cells.empty())
			{
				continue;
			}

			// Associate region, if already taken then skip
			for (int64 Key : Cells)
			{
				const auto It = LeavesOfCell.find(Key);
				if (It == LeavesOfCell.end())
				{
					continue;
				}

				for (int Leaf : It->second)
				{
					if (Occupied.find(Leaf) != Occupied.end() && HoistedLeaves.find(Leaf) == HoistedLeaves.end())
					{
						Region.insert(Leaf);
					}
				}
			}

			if (Region.empty())
			{
				JOULE_LOG(Display, Hoist, "Cluster skipped: %d cell(s) claim no occupied leaf", static_cast<int>(Cells.size()));
				continue;
			}

			const int MaxBands = std::max(0, Settings.Hoist.MaxBands);

			FSurfaceVerdict Verdict;

			int Band = 0;
			int RestFaces = 0;
			bool bClipOk = true;

			// The hoisted region should be a disk, so we keep growing in "bands" until we meet that certification
			for (; Band <= MaxBands; ++Band)
			{
				LeafIsland = FLeafSplit{};

				// Current band split
				FLeafSplit Rest;
				bClipOk = ClipToLeafRegion(Ctx, Cur.Sub, LeafIdx, Region, LeafIsland, Rest);
				if (!bClipOk)
				{
					break;
				}

				// Run verdict
				RestFaces = Rest.Chart.Mesh.NumFaces();
				Verdict = SurfaceVerdict(LeafIsland.Chart.Mesh);

				JOULE_LOG(Display, Hoist, "Band %d: %d leaf/leaves -> %d tris (%lld whole, %lld frag, %lld repaired, %lld dropped), %d left in parent | comps %d loops %d chi %d genus %g pinch %d nm %d %hs",
					Band, static_cast<int>(Region.size()), LeafIsland.Chart.Mesh.NumFaces(), static_cast<int64>(LeafIsland.NumWhole),
					static_cast<int64>(LeafIsland.NumClipped), static_cast<int64>(LeafIsland.NumRepaired),
					static_cast<int64>(LeafIsland.NumDropped), RestFaces, Verdict.Comps, Verdict.LoopsCounted, Verdict.Chi,
					Verdict.Genus, Verdict.Pinch, Verdict.NonManifold, Verdict.IsDiskStrict() ? "DISK" : Verdict.Why());

				// If ready, just stop here
				if (Verdict.IsDiskStrict() && LeafIsland.Chart.Mesh.NumFaces() >= Floor && RestFaces >= Floor)
				{
					break;
				}

				// Out of bands?
				if (Band == MaxBands)
				{
					break;
				}

				// Invalid band, so grow by its outer ring
				std::set<int> Ring;
				for (int Leaf : Region)
				{
					if (Leaf < 0 || Leaf >= static_cast<int>(LeafG.Incident.size()))
					{
						continue;
					}

					for (int ContactId : LeafG.Incident[Leaf].Contacts)
					{
						const FLeafContact& Contact = LeafG.Contacts[ContactId];
						const int Neighbor = (Contact.A == Leaf) ? Contact.B : Contact.A;

						const bool bOccupied = Occupied.find(Neighbor) != Occupied.end();
						const bool bFresh = Region.find(Neighbor) == Region.end() && HoistedLeaves.find(Neighbor) == HoistedLeaves.end();
						if (Neighbor >= 0 && bOccupied && bFresh)
						{
							Ring.insert(Neighbor);
						}
					}
				}

				// No ring? Band will never work
				if (Ring.empty())
				{
					JOULE_LOG(Display, Hoist, "Band %d: no occupied neighbour leaves left", Band);
					break;
				}

				Region.insert(Ring.begin(), Ring.end());
			}

			// If failed, dump it
			if (!bClipOk || !Verdict.IsDiskStrict() || LeafIsland.Chart.Mesh.NumFaces() < Floor || RestFaces < Floor)
			{
				const char* Why = !bClipOk ? "degenerate_clip"
				                : !Verdict.IsDiskStrict() ? Verdict.Why()
				                : (LeafIsland.Chart.Mesh.NumFaces() < Floor) ? "below_floor" : "swallowed_chart";

				JOULE_LOG(Display, Hoist, "Cluster rejected (%hs) after %d band(s): %d tris, %d leaf/leaves",
					Why, Band, LeafIsland.Chart.Mesh.NumFaces(), static_cast<int>(Region.size()));
				continue;
			}

			const MatXi& Vc = SubCache.Binding.Vc;
			for (int Tri = 0; Tri < SubMesh.NumFaces(); ++Tri)
			{
				const auto It = LeavesOfCell.find(PackCellKey(Vc(Tri, 0), Vc(Tri, 1), Vc(Tri, 2)));
				if (It == LeavesOfCell.end())
				{
					continue;
				}

				for (int Leaf : It->second)
				{
					if (Region.count(Leaf))
					{
						RegionFaces.push_back(Tri);
						break;
					}
				}
			}

			if (RegionFaces.empty())
			{
				continue;
			}

			double Before    = 0;
			double BeforeMax = 0;

			for (int Face : RegionFaces)
			{
				Before += Sd(Face);
				BeforeMax = std::max(BeforeMax, Sd(Face));
			}

			Before /= RegionFaces.size();

			FChart IslandChart = std::move(LeafIsland.Chart);
			FMesh& IslandMesh = IslandChart.Mesh;

			// TODO: Redundant
			AddLeafBoundaryCuts(Ctx, IslandChart, Cur.Sub, Region);

			JOULE_LOG(Display, Hoist, "Leaf island: %lld whole + %lld frag(s), %lld repaired, %lld dropped -> %d tris",
			          static_cast<int64>(LeafIsland.NumWhole), static_cast<int64>(LeafIsland.NumClipped),
			          static_cast<int64>(LeafIsland.NumRepaired), static_cast<int64>(LeafIsland.NumDropped), IslandMesh.NumFaces());

			JOULE_CHECK(Sc.Ids);
			const int IslandScope = Sc.Ids->Alloc();
			EmitScopeEvent(Inner, IslandScope, Cur.Scope, Sc.Depth + Cur.Depth + 1,
			               "island " + std::to_string(Res.Islands.size()));

			FScopeTagSink IslandTag(Inner, IslandScope);
			FVizSink* IslandRec = Inner ? &IslandTag : nullptr;

			// If this is closed, for whatever reason, open it
			if (BoundaryLoops(IslandMesh).empty())
			{
				JOULE_LOG(Display, Hoist, "Island is CLOSED (no boundary) -> GridSeamOpen");

				GridSeamOpen(Ctx, IslandChart, IslandRec);
				IslandMesh.ComputeFeatures();

				// Failed?
				if (BoundaryLoops(IslandMesh).empty())
				{
					JOULE_LOG(Warning, Hoist, "GridSeamOpen left the island closed -- skipping (unsolvable)");
					continue;
				}
			}

			EInitTutte Init = EInitTutte::Ok;

			// Islands may not need a cold start
			if (Settings.Hoist.bIslandWarmStart)
			{
				const std::vector<FBoundaryLoop> IsLoops = BoundaryLoops(IslandMesh);
				const std::vector<int32>* Longest = &IsLoops[0].Verts;

				// Get longest loop
				for (const FBoundaryLoop& Loop : IsLoops)
				{
					if (Loop.Verts.size() > Longest->size())
					{
						Longest = &Loop.Verts;
					}
				}

				// Mark all as fixed
				IslandMesh.FixedVerts.clear();
				IslandMesh.FixedVerts.insert((*Longest)[0]);

				JOULE_LOG(Display, Hoist, "Island warm start: %d tris | carried %d cut face(s), %d vox override(s), %d leaf/leaves",
				          IslandMesh.NumFaces(), IslandChart.Topology.Cuts().Num(),
				          static_cast<int>(IslandChart.Topology.VoxOverrides().size()),
				          static_cast<int>(IslandChart.Field.Carry.Leaves.size()));
			}
			else
			{
				// Fully cold
				Init = InitTutte(IslandMesh);
			}

			// Tutte conditioning
			IslandMesh.bConditionFeatures = true;
			if (ConformTutteConditioning(IslandChart) > 0)
			{
				Init = InitTutte(IslandMesh);
			}

			// An island that cannot be embedded is skipped; the others still hoist
			if (Init != EInitTutte::Ok)
			{
				JOULE_LOG(Warning, Hoist, "Island Tutte init failed (%d) -- skipping", static_cast<int32>(Init));
				continue;
			}

			// Optimize with cuts, recursive hoisting through work loop
			FCutTrace Trace = OptimizeWithSlits(
				Ctx, IslandChart, MaxCuts, GeomIter, ProbeIters, Thres, WScaf,
				FSolveMode{/*PackOverride*/ 0.0}, nullptr, 0, IslandRec
			);

			VecX SdAfter = SD::EnergyPerElem(IslandMesh, IslandMesh.V);

			JOULE_LOG(Display, Hoist, "D%d island: %zu tris  SD %g->%g (max %g->%g)  cuts=%zu",
			         Cur.Depth, RegionFaces.size(), Before, SdAfter.mean(), BeforeMax, SdAfter.maxCoeff(), Trace.Slits.size());

			// TODO: This scattered diagnostics code should be improved
			for (int Face : RegionFaces)
			{
				ChildOfFace[Face] = LocalChild;
			}

			++LocalChild;

			const int IslandIdx = static_cast<int>(Res.Islands.size());

			// Add island
			FHoistIsland Island;
			Island.Chart = IslandChart.Copy();
			Island.ParentChart = Cur.Chart;
			HoistedLeaves.insert(Region.begin(), Region.end());
			Res.Islands.push_back(std::move(Island));
			Res.IslandTraces.push_back(std::move(Trace));

			// Recurse if needed
			if (Cur.Depth < MaxD && SdAfter.maxCoeff() > Thr * SdAfter.mean() && IslandMesh.NumFaces() > 2 * Floor)
			{
				FWork Child;
				Child.Sub = IslandChart.Copy();
				Child.Depth = Cur.Depth + 1;
				Child.Scope = IslandScope;
				Child.Chart = IslandIdx;
				Queue.push_back(std::move(Child));
			}
		}

		if (LocalChild > 0)
		{
			EmitHoistOverlay(Inner, Cur.Scope, SubMesh, ChildOfFace, LocalChild);
		}

		if (!HoistedLeaves.empty())
		{
			FLeafSplit Gone;
			FLeafSplit Kept;

			if (!ClipToLeafRegion(Ctx, Cur.Sub, LeafIdx, HoistedLeaves, Gone, Kept))
			{
				JOULE_LOG(Warning, Hoist, "%hs re-tessellation produced a degenerate piece -- leaving it as-is", (Cur.Chart < 0) ? "main" : "island");
				continue;
			}

			AddLeafBoundaryCuts(Ctx, Kept.Chart, Cur.Sub, HoistedLeaves);

			FChart& Dst = (Cur.Chart < 0) ? Chart : Res.Islands[Cur.Chart].Chart;

			JOULE_LOG(Display, Hoist, "%hs re-tessellated on leaves: %d -> %d tris (%lld whole + %lld frag kept, %lld repaired, %lld dropped)",
			          (Cur.Chart < 0) ? "main" : "island", SubMesh.NumFaces(),
				Kept.Chart.Mesh.NumFaces(), static_cast<int64>(Kept.NumWhole), static_cast<int64>(Kept.NumClipped),
				static_cast<int64>(Kept.NumRepaired), static_cast<int64>(Kept.NumDropped));

			if (Kept.Chart.Mesh.NumFaces() == 0)
			{
				JOULE_LOG(Display, Hoist, "%hs fully hoisted away -- leaving it as-is for the packer to skip", (Cur.Chart < 0) ? "main" : "island");
			}
			else
			{
				Dst.Replace(std::move(Kept.Chart));
			}
		}
	}

	JOULE_LOG(Display, Hoist, "Done: %zu islands", Res.Islands.size());

	return Res;
}
