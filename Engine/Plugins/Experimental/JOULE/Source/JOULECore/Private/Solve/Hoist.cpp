// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Internal/JOULE/Solve/Hoist.h"

#include "JOULECore/Internal/JOULE/Atlas/Pack.h"
#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Solve/Energy/SymmetricDirichlet.h"
#include "JOULECore/Internal/JOULE/Cuts/SeamOpen.h"
#include "JOULECore/Internal/JOULE/Topology/Disk.h"
#include "JOULECore/Internal/JOULE/Topology/Edge.h"
#include "JOULECore/Internal/JOULE/Topology/Tutte.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULECore/Internal/JOULE/Voxel/FieldCache.h"
#include "JOULECore/Internal/JOULE/Voxel/JouleField.h"
#include "JOULECore/Internal/JOULE/Voxel/LeafGraph.h"
#include "JOULE/Core/JouleConfig.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "JOULECore/Internal/JOULE/Solve/HoistCover.h"
#include "JOULECore/Internal/JOULE/Solve/LeafClip.h"
#include "JOULECore/Internal/JOULE/Topology/Tear.h"
#include "Misc/Paths.h"

#include <algorithm>
#include <atomic>
#include <deque>
#include <fstream>
#include <map>
#include <set>
#include <utility>
#include <vector>

static std::atomic<int> GScopeSeq{1};
static thread_local int32 GScopeLaneBase = -1;
static thread_local int32 GScopeLaneNext = 0;

int32 JOULE::AllocScope()
{
	// Inside a chart lane the ids are lane-local and deterministic
	if (GScopeLaneBase >= 0)
	{
		return GScopeLaneBase + GScopeLaneNext++;
	}

	return GScopeSeq.fetch_add(1);
}

JOULE::FScopeIdLane::FScopeIdLane(int32 Lane) : PrevBase(GScopeLaneBase), PrevNext(GScopeLaneNext)
{
	GScopeLaneBase = (Lane + 1) << GScopeLaneShift;
	GScopeLaneNext = 0;
}

JOULE::FScopeIdLane::~FScopeIdLane()
{
	GScopeLaneBase = PrevBase;
	GScopeLaneNext = PrevNext;
}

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

static void PackAndEmitAtlas(JOULE::FMesh& Mesh, JOULE::FHoistResult& Res, JOULE::FVizSink* Rec, const JOULE::FSolveScope& Sc)
{
	std::vector<JOULE::FAtlasCell> Cells;

	const bool bEmitAtlas = Rec && Sc.Parent < 0;
	JOULE::PackAtlas(Mesh, Res.Islands, Res.AtlasV, Res.AtlasRest, Res.AtlasF, Res.AtlasChart, bEmitAtlas ? &Cells : nullptr);

	if (!bEmitAtlas)
	{
		return;
	}

	for (size_t Ci = 0; Ci < Cells.size(); ++Ci)
	{
		const JOULE::FAtlasCell& Cell = Cells[Ci];
		JOULE::FMesh& Chart = (Cell.Src < 0) ? Mesh : Res.Islands[Cell.Src].Mesh;

		const int Topo = Rec->NewTopo(Chart.VRest, Chart.F);
		JOULE::EmitFieldConn(Rec, Topo, Chart);

		std::vector<float> CornerU = JOULE::MatToF32(JOULE::FieldCornerUvSlots(Chart, Chart.V));

		const int Bin = Rec->NextBinId();
		if (Bin >= 0)
		{
			Rec->PutBin(Bin, std::string((const char*)CornerU.data(), 4 * CornerU.size()));
		}

		const JOULE::Vec3 PMin = JOULE::GridPMin(Chart);
		const double Scale = JOULE::GridScale(Chart);

		Rec->Emit(JOULE::Events::AtlasChart(static_cast<int32>(Ci), Topo, Cell.S, Cell.Mnx, Cell.Mny, Cell.Offx, Cell.Offy,
		                                    PMin, Scale, Bin));

		Res.AtlasCharts.push_back(JOULE::FAtlasChartRef{Cell.Src, Topo});
	}

	std::vector<int32> ChartOfFace(Res.AtlasChart.size());
	for (int32 i = 0; i < Res.AtlasChart.size(); ++i)
	{
		ChartOfFace[i] = Res.AtlasChart(i);
	}

	Rec->Emit(JOULE::Events::Atlas(Res.AtlasV, Res.AtlasRest, Res.AtlasF, ChartOfFace));
}

JOULE::FHoistResult JOULE::OptimizeWithHoist(
	const FBuildContext& Ctx, FMesh& Mesh, int32 MaxCuts,
	int32 GeomIter, int32 ProbeIters, double Thres,
	double WScaf, std::vector<FMesh>* SeverOut, int32 SeverDepth,
	FVizSink* Rec, FSolveScope Sc)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::Hoist);
	FHoistResult Res;

	// Every event of this scope carries its id; the ambient readers see the same tagged sink
	FDropDoneSink Filt(Rec);
	FScopeTagSink Tag(Ctx.Config.Hoist.bEnabled ? static_cast<FVizSink*>(&Filt) : Rec, Sc.Id);
	FVizSink* Inner = Rec ? &Tag : nullptr;
	FAmbientVizScope Ambient(Inner);

	// If disabled, just pass to slits
	if (!Ctx.Config.Hoist.bEnabled)
	{
		if (Rec && Sc.Id > 0)
		{
			Inner->Emit(Events::Scope(Sc.Id, Sc.Parent, Sc.Depth, Sc.Label, Sc.Chart));
		}

		Res.Main = OptimizeWithSlits(Ctx, Mesh, MaxCuts, GeomIter, ProbeIters, Thres, WScaf, FSolveMode{}, SeverOut, SeverDepth, Inner);

		// Severed? Upstream packs the sub-charts
		if (SeverOut && !SeverOut->empty())
		{
			return Res;
		}

		PackAndEmitAtlas(Mesh, Res, Rec, Sc);

		return Res;
	}

	EmitScopeEvent(Inner, Sc.Id, Sc.Parent, Sc.Depth, Sc.Label, Sc.Chart);

	// Optimize with slits
	Res.Main = OptimizeWithSlits(
		Ctx, Mesh, MaxCuts, GeomIter, ProbeIters, Thres, WScaf,
		FSolveMode{}, SeverOut, SeverDepth, Inner
	);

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
	const int HRes   = Settings.Hoist.Res >= 0 ? Settings.Hoist.Res : Mesh.Field.Res;

	struct FWork
	{
		FMesh Sub;
		int Depth;
		int Scope;
		int Chart;
	};

	std::deque<FWork> Queue;
	{
		FWork Seed;
		Seed.Sub = CopyMesh(Mesh);
		Seed.Depth = 0;
		Seed.Scope = Sc.Id;
		Seed.Chart = -1;

		Queue.push_back(std::move(Seed));
	}

	JOULE_LOG(Display, Hoist, "Start (GAP=%g THR=%g FLOOR=%d DEPTH=%d RES=%d)", Gap, Thr, Floor, MaxD, HRes);

	while (!Queue.empty())
	{
		FWork Cur = std::move(Queue.front());
		Queue.pop_front();

		VecX Sd = SD::EnergyPerElem(Cur.Sub, Cur.Sub.V);

		std::vector<int> ChildOfFace(Cur.Sub.NumFaces(), -1);
		int LocalChild = 0;

		// Perform a radial cover of the relevant cells to hoist
		std::set<int64> HoistedCells;
		std::vector<FCoverVolume> CellCover = RadialCoverCells(Cur.Sub, Sd, Gap, Thr);
		const size_t NumClusters = CellCover.size();
		
		FLeafIndex LeafIdx;
		LeafIdx.Build(Cur.Sub);
		
		FLeafGraph LeafG;
		LeafG = BuildLeafGraph(LeafCoords(Cur.Sub), LeafDepths(Cur.Sub), LatticeDepth(Cur.Sub));
		
		std::map<int64, std::vector<int>> LeavesOfCell;
		LeafIdx.LeavesByCentreCell(LeavesOfCell);

		std::set<int> Occupied;
		std::set<int> HoistedLeaves;

		std::vector<int> Cand;
		std::vector<Vec3> Poly;

		// Build occupied set
		for (int Tri = 0; Tri < Cur.Sub.NumFaces(); ++Tri)
		{
			const Vec3 A = Cur.Sub.VRest.row(Cur.Sub.F(Tri, 0)).transpose();
			const Vec3 B = Cur.Sub.VRest.row(Cur.Sub.F(Tri, 1)).transpose();
			const Vec3 C = Cur.Sub.VRest.row(Cur.Sub.F(Tri, 2)).transpose();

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
			LeafIdx.NumLeaves(), static_cast<int>(Occupied.size()), static_cast<int>(LeafG.Contacts.size()), LatticeDepth(Cur.Sub));

		// Hoist per cluster
		for (size_t Ci = 0; Ci < NumClusters; ++Ci)
		{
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
			
			FDiskVerdict Verdict;
			
			int Band = 0;
			int RestFaces = 0;
			
			// The hoisted region should be a disk, so we keep growing in "bands" until we meet that certification
			for (; Band <= MaxBands; ++Band)
			{
				LeafIsland = FLeafSplit{};
				
				// Current band split
				FLeafSplit Rest;
				ClipToLeafRegion(Ctx, Cur.Sub, LeafIdx, Region, LeafIsland, Rest);

				// Run verdict
				RestFaces = Rest.Mesh.NumFaces();
				Verdict = DiskVerdict(LeafIsland.Mesh);

				JOULE_LOG(Display, Hoist, "Band %d: %d leaf/leaves -> %d tris (%lld whole, %lld frag, %lld repaired, %lld dropped), %d left in parent | comps %d loops %d chi %d genus %g pinch %d nm %d %hs",
					Band, static_cast<int>(Region.size()), LeafIsland.Mesh.NumFaces(), static_cast<int64>(LeafIsland.NumWhole),
					static_cast<int64>(LeafIsland.NumClipped), static_cast<int64>(LeafIsland.NumRepaired),
					static_cast<int64>(LeafIsland.NumDropped), RestFaces, Verdict.Comps, Verdict.Loops, Verdict.Chi,
					Verdict.Genus, Verdict.Pinch, Verdict.NonManifold, Verdict.bReady ? "DISK" : Verdict.Why());

				// If ready, just stop here
				if (Verdict.bReady && LeafIsland.Mesh.NumFaces() >= Floor && RestFaces >= Floor)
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

						if (Neighbor >= 0 && Occupied.find(Neighbor) != Occupied.end() && Region.find(Neighbor) == Region.end() && HoistedLeaves.find(Neighbor) == HoistedLeaves.end())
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
			if (!Verdict.bReady || LeafIsland.Mesh.NumFaces() < Floor || RestFaces < Floor)
			{
				const char* Why = !Verdict.bReady ? Verdict.Why()
				                : (LeafIsland.Mesh.NumFaces() < Floor) ? "below_floor" : "swallowed_chart";

				JOULE_LOG(Display, Hoist, "Cluster rejected (%hs) after %d band(s): %d tris, %d leaf/leaves",
					Why, Band, LeafIsland.Mesh.NumFaces(), static_cast<int>(Region.size()));
				continue;
			}

			const MatXi& Vc = SampleVc(Cur.Sub);
			for (int Tri = 0; Tri < Cur.Sub.NumFaces(); ++Tri)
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

			FMesh IslandMesh;
			IslandMesh = std::move(LeafIsland.Mesh);
			CarrySourceBoundary(IslandMesh, Cur.Sub);
			
			// TODO: Redundant
			AddLeafBoundaryCuts(IslandMesh, Cur.Sub, Region);

			JOULE_LOG(Display, Hoist, "Leaf island: %lld whole + %lld frag(s), %lld repaired, %lld dropped -> %d tris", static_cast<int64>(LeafIsland.NumWhole), static_cast<int64>(LeafIsland.NumClipped),
			          static_cast<int64>(LeafIsland.NumRepaired), static_cast<int64>(LeafIsland.NumDropped), IslandMesh.NumFaces());

			if (HRes != IslandMesh.Field.Res)
			{
				JOULE_LOG(Display, Hoist, "HoistRes=%d ignored for this island: the volumetric path is pinned to the parent lattice (res %d)", HRes, IslandMesh.Field.Res);
			}

			const int IslandScope = AllocScope();
			EmitScopeEvent(Inner, IslandScope, Cur.Scope, Sc.Depth + Cur.Depth + 1,
			               "island " + std::to_string(Res.Islands.size()));

			FScopeTagSink IslandTag(Inner, IslandScope);
			FVizSink* IslandRec = Inner ? &IslandTag : nullptr;
			FAmbientVizScope IslandAmbient(IslandRec);

			// If this is closed, for whatever reason, open it
			if (BoundaryLoops(IslandMesh).empty())
			{
				JOULE_LOG(Display, Hoist, "Island is CLOSED (no boundary) -> GridSeamOpen");
				
				GridSeamOpen(Ctx, IslandMesh);
				IslandMesh.ComputeFeatures();
				
				// Failed?
				if (BoundaryLoops(IslandMesh).empty())
				{
					JOULE_LOG(Warning, Hoist, "GridSeamOpen left the island closed -- skipping (unsolvable)");
					continue;
				}
			}
			
			bool bFailedTutte = false;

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

				JOULE_LOG(Display, Hoist, "Island warm start: %d tris | carried %d cut face(s), %d vox override(s), %d leaf/leaves", IslandMesh.NumFaces(), IslandMesh.Field.Cuts.Num(),
				          static_cast<int>(IslandMesh.Field.VoxOverride.size()),
				          static_cast<int>(IslandMesh.Field.Leaves.size()));
			}
			else
			{
				// Fully cold
				bFailedTutte = InitTutte(IslandMesh);
			}

			// Tutte conditioning
			IslandMesh.bConditionFeatures = true;
			if (ConformTutteConditioning(IslandMesh) > 0)
			{
				bFailedTutte = InitTutte(IslandMesh);
			}
			
			// If we fully failed to embed it, just abort
			if (bFailedTutte)
			{
				break;
			}

			// Optimize with cuts, recursive hoisting through work loop
			FCutTrace Trace = OptimizeWithSlits(
				Ctx, IslandMesh, MaxCuts, GeomIter, ProbeIters, Thres, WScaf,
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
			Island.Mesh = CopyMesh(IslandMesh);
			Island.ParentChart = Cur.Chart;
			Island.ParentFaces.clear();
			HoistedLeaves.insert(Region.begin(), Region.end());
			Res.Islands.push_back(std::move(Island));

			// Recurse if needed
			if (Cur.Depth < MaxD && SdAfter.maxCoeff() > Thr * SdAfter.mean() && IslandMesh.NumFaces() > 2 * Floor)
			{
				FWork Child;
				Child.Sub = CopyMesh(IslandMesh);
				Child.Depth = Cur.Depth + 1;
				Child.Scope = IslandScope;
				Child.Chart = IslandIdx;
				Queue.push_back(std::move(Child));
			}
		}

		if (LocalChild > 0)
		{
			EmitHoistOverlay(Inner, Cur.Scope, Cur.Sub, ChildOfFace, LocalChild);
		}

		if (!HoistedLeaves.empty())
		{
			FLeafSplit Gone;
			FLeafSplit Kept;

			ClipToLeafRegion(Ctx, Cur.Sub, LeafIdx, HoistedLeaves, Gone, Kept);
			AddLeafBoundaryCuts(Kept.Mesh, Cur.Sub, HoistedLeaves);
			CarrySourceBoundary(Kept.Mesh, Cur.Sub);

			FMesh& Dst = (Cur.Chart < 0) ? Mesh : Res.Islands[Cur.Chart].Mesh;

			JOULE_LOG(Display, Hoist, "%hs re-tessellated on leaves: %d -> %d tris (%lld whole + %lld frag kept, %lld repaired, %lld dropped)", (Cur.Chart < 0) ? "main" : "island", Cur.Sub.NumFaces(),
				Kept.Mesh.NumFaces(), static_cast<int64>(Kept.NumWhole), static_cast<int64>(Kept.NumClipped),
				static_cast<int64>(Kept.NumRepaired), static_cast<int64>(Kept.NumDropped));

			if (Kept.Mesh.NumFaces() == 0)
			{
				JOULE_LOG(Display, Hoist, "%hs fully hoisted away -- leaving it as-is for the packer to skip", (Cur.Chart < 0) ? "main" : "island");
			}
			else
			{
				Dst = std::move(Kept.Mesh);
			}
		}
	}

	JOULE_LOG(Display, Hoist, "Done: %zu islands", Res.Islands.size());

	PackAndEmitAtlas(Mesh, Res, Rec, Sc);

	if (Rec && Sc.Parent < 0)
	{
		Rec->Emit(Events::HoistDone(static_cast<int>(Res.Main.Slits.size()), static_cast<int>(Res.Islands.size())));
	}

	return Res;
}
