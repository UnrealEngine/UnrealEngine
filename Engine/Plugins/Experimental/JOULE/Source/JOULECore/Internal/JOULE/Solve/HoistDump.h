// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Solve/HoistCover.h"
#include "JOULECore/Internal/JOULE/Solve/LeafClip.h"
#include "JOULECore/Internal/JOULE/Topology/Edge.h"
#include "JOULECore/Internal/JOULE/Voxel/FieldCache.h"
#include "JOULE/Core/JouleConfig.h"
#include "HAL/FileManager.h"
#include "HAL/Platform.h"
#include "Misc/Paths.h"

#include <atomic>
#include <cstdio>
#include <deque>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace JOULE
{
	static std::atomic<int> GRejectSeq{0};

	static std::vector<int> FaceComponents(const FMesh& Mesh, int& OutCount)
	{
		std::map<uint64, std::vector<int>> E2T;
		for (int Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			for (int Corner = 0; Corner < 3; ++Corner)
			{
				E2T[PackUndirectedEdge(Mesh.F(Tri, Corner), Mesh.F(Tri, (Corner + 1) % 3))].push_back(Tri);
			}
		}

		std::vector<int> Comp(Mesh.NumFaces(), -1);
		int Next = 0;

		for (int Seed = 0; Seed < Mesh.NumFaces(); ++Seed)
		{
			if (Comp[Seed] >= 0)
			{
				continue;
			}

			std::deque<int> Queue{Seed};
			Comp[Seed] = Next;

			while (!Queue.empty())
			{
				const int Tri = Queue.front();
				Queue.pop_front();

				for (int Corner = 0; Corner < 3; ++Corner)
				{
					for (int Neighbor : E2T[PackUndirectedEdge(Mesh.F(Tri, Corner), Mesh.F(Tri, (Corner + 1) % 3))])
					{
						if (Comp[Neighbor] < 0)
						{
							Comp[Neighbor] = Next;
							Queue.push_back(Neighbor);
						}
					}
				}
			}

			++Next;
		}

		OutCount = Next;

		return Comp;
	}

	static std::string DumpNum(double X)
	{
		char B[40];
		std::snprintf(B, sizeof(B), "%.9g", X);

		return std::string(B);
	}

	static std::string DumpMeshJson(const FMesh& Mesh)
	{
		std::string Out = "{\"nv\":" + std::to_string(Mesh.NumVerts()) + ",\"nt\":" + std::to_string(Mesh.NumFaces());
		Out += ",\"rest\":[";
		for (int Vert = 0; Vert < Mesh.NumVerts(); ++Vert)
		{
			for (int d = 0; d < 3; ++d)
			{
				if (Vert || d)
				{
					Out += ',';
				}
				Out += DumpNum(Mesh.VRest(Vert, d));
			}
		}

		Out += "],\"uv\":[";
		for (int Vert = 0; Vert < Mesh.NumVerts(); ++Vert)
		{
			for (int d = 0; d < 2; ++d)
			{
				if (Vert || d)
				{
					Out += ',';
				}
				Out += DumpNum(Mesh.V(Vert, d));
			}
		}

		Out += "],\"tris\":[";
		for (int Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			for (int Corner = 0; Corner < 3; ++Corner)
			{
				if (Tri || Corner)
				{
					Out += ',';
				}
				Out += std::to_string(Mesh.F(Tri, Corner));
			}
		}

		Out += "]}";

		return Out;
	}

	static std::string DumpCutsJson(const FMesh& Mesh)
	{
		std::string Out = "[";
		const std::vector<FCutFace>& All = Mesh.Field.Cuts.All();
		for (size_t i = 0; i < All.size(); ++i)
		{
			if (i)
			{
				Out += ',';
			}
			Out += "[" + std::to_string(All[i].Depth) + "," + std::to_string(All[i].Axis) + ","
			    + std::to_string(All[i].I[0]) + "," + std::to_string(All[i].I[1]) + "," + std::to_string(All[i].I[2]) + "]";
		}

		return Out + "]";
	}

	static std::string DumpIntsJson(const std::vector<int>& Values)
	{
		std::string Out;
		for (size_t i = 0; i < Values.size(); ++i)
		{
			if (i)
			{
				Out += ',';
			}
			Out += std::to_string(Values[i]);
		}

		return Out;
	}

	static std::string DumpLoopsJson(const std::vector<FBoundaryLoop>& Loops)
	{
		std::string Out;
		for (size_t l = 0; l < Loops.size(); ++l)
		{
			if (l)
			{
				Out += ',';
			}
			Out += "[" + DumpIntsJson(Loops[l].Verts) + "]";
		}

		return Out;
	}

	static std::string DumpCellsJson(const std::set<int64>& Cells)
	{
		std::string Out;
		bool bFirst = true;

		for (int64 Key : Cells)
		{
			int32 i;
			int32 j;
			int32 k;
			UnpackCellKey(Key, i, j, k);

			if (!bFirst)
			{
				Out += ',';
			}
			bFirst = false;
			Out += "[" + std::to_string(i) + "," + std::to_string(j) + "," + std::to_string(k) + "]";
		}

		return Out;
	}

	static std::string DumpCompSizesJson(const std::map<int, int>& CompSize)
	{
		std::string Out;
		bool bFirst = true;

		for (const auto& [CompId, FaceCount] : CompSize)
		{
			if (!bFirst)
			{
				Out += ',';
			}
			bFirst = false;
			Out += "[" + std::to_string(CompId) + "," + std::to_string(FaceCount) + "]";
		}

		return Out;
	}

	static std::string DumpLatticeJson(FMesh& Parent)
	{
		const FJouleCache& Cache = GetCache(Parent);
		std::string Out = ",\"lattice_depth\":" + std::to_string(Cache.Coupling.LatticeDepth);
		const int NumLeaf = static_cast<int>(Cache.Coupling.LeafBox.rows());
		Out += ",\"leaf_box\":[";
		for (int i = 0; i < NumLeaf; ++i)
		{
			for (int k = 0; k < 6; ++k)
			{
				if (i || k)
				{
					Out += ',';
				}
				Out += DumpNum(Cache.Coupling.LeafBox(i, k));
			}
		}

		Out += "],\"leaf_i\":[";
		for (int i = 0; i < NumLeaf && Cache.Coupling.LeafI.rows() == NumLeaf; ++i)
		{
			for (int k = 0; k < 3; ++k)
			{
				if (i || k)
				{
					Out += ',';
				}
				Out += std::to_string(Cache.Coupling.LeafI(i, k));
			}
		}

		Out += "],\"leaf_depth\":[";
		for (int i = 0; i < NumLeaf && Cache.Coupling.LeafDepth.size() == NumLeaf; ++i)
		{
			if (i)
			{
				Out += ',';
			}
			Out += std::to_string(Cache.Coupling.LeafDepth(i));
		}

		Out += "],\"tri_leafkey\":[";
		const int NumFace = Parent.NumFaces();
		const bool bHaveCidx = Cache.Binding.CornerIdx.rows() >= NumFace && Cache.Binding.CornerIdx.cols() >= 1;
		for (int Tri = 0; Tri < NumFace; ++Tri)
		{
			if (Tri)
			{
				Out += ',';
			}
			Out += std::to_string(bHaveCidx ? Cache.Binding.CornerIdx(Tri, 0) : -1);
		}

		Out += "]";

		JOULE_LOG(Display, Hoist, "Dump: adaptive lattice depth %d, %d leaf/leaves, per-tri leaf key %hs",
			Cache.Coupling.LatticeDepth, NumLeaf, bHaveCidx ? "present" : "UNAVAILABLE");

		return Out;
	}

	static std::string DumpRegionJson(const FLeafIndex& Idx, const std::set<int>& RegionLeaves)
	{
		std::string Out = ",\"region_leaf\":[";
		bool bFirst = true;
		for (int Leaf : RegionLeaves)
		{
			if (!bFirst)
			{
				Out += ',';
			}
			bFirst = false;
			Out += std::to_string(Leaf);
		}

		Out += "],\"region_box\":[";
		bFirst = true;
		for (int Leaf : RegionLeaves)
		{
			for (int k = 0; k < 6; ++k)
			{
				if (!bFirst)
				{
					Out += ',';
				}
				bFirst = false;
				Out += DumpNum((*Idx.Box)(Leaf, k));
			}
		}
		Out += "]";

		return Out;
	}

	static void DumpRejectedCluster(const FBuildContext& Ctx, FMesh& Parent,
	                                const FMesh& Island, const std::set<int64>& Cells,
	                                int64 NumWhole, int64 NumClipped, int64 NumDropped, const char* Reason,
	                                int Depth, int Seq, const FLeafIndex* Idx = nullptr,
	                                const std::set<int>* RegionLeaves = nullptr)
	{
		if (!Ctx.Config.Hoist.bDumpRejects || !IsJOULEDumpEnabled())
		{
			return;
		}

		const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("JouleHoistRejects"));
		IFileManager::Get().MakeDirectory(*Dir, /*Tree*/ true);
		const FString Path = FPaths::Combine(Dir, FString::Printf(TEXT("reject_%03d.json"), Seq));

		int NumComp = 0;
		const std::vector<int> Comp = FaceComponents(Island, NumComp);

		std::map<int, int> CompSize;
		for (int CompId : Comp)
		{
			++CompSize[CompId];
		}

		const std::vector<FBoundaryLoop> Loops = BoundaryLoops(Island);
		const Vec3 PMin = GridPMin(Parent);
		const double Scale = GridScale(Parent);

		std::string Json = "{\"reason\":\"";
		Json += Reason;
		Json += "\",\"seq\":" + std::to_string(Seq) + ",\"depth\":" + std::to_string(Depth);
		Json += ",\"grid\":{\"res\":" + std::to_string(GridRes(Parent))
		      + ",\"pmin\":[" + DumpNum(PMin.x()) + "," + DumpNum(PMin.y()) + "," + DumpNum(PMin.z()) + "]"
		      + ",\"scale\":" + DumpNum(Scale) + "}";
		Json += DumpLatticeJson(Parent);
		Json += ",\"cells\":[" + DumpCellsJson(Cells);

		// Close "cells"
		Json += "]";

		if (Idx && RegionLeaves && Idx->Box)
		{
			Json += DumpRegionJson(*Idx, *RegionLeaves);
		}

		Json += ",\"counts\":{\"whole\":" + std::to_string(NumWhole) + ",\"clipped\":" + std::to_string(NumClipped)
		      + ",\"dropped\":" + std::to_string(NumDropped) + ",\"components\":" + std::to_string(NumComp)
		      + ",\"loops\":" + std::to_string(Loops.size()) + "}";

		Json += ",\"comp_sizes\":[" + DumpCompSizesJson(CompSize);
		Json += "],\"comp\":[" + DumpIntsJson(Comp);
		Json += "],\"loops\":[" + DumpLoopsJson(Loops);

		Json += "],\"parent\":" + DumpMeshJson(Parent);
		Json += ",\"island\":" + DumpMeshJson(Island);
		Json += ",\"parent_cuts\":" + DumpCutsJson(Parent);
		Json += ",\"island_cuts\":" + DumpCutsJson(Island);

		Json += "}";

		std::ofstream Out(TCHAR_TO_UTF8(*Path));
		if (!Out)
		{
			JOULE_LOG(Display, Hoist, "Reject dump FAILED to open %hs", TCHAR_TO_UTF8(*Path));
			return;
		}

		Out << Json;

		JOULE_LOG(Display, Hoist, "Reject dump -> %hs (%d parent tris, %d island tris, %d cell(s), %d component(s), %d loop(s))",
			TCHAR_TO_UTF8(*Path), Parent.NumFaces(), Island.NumFaces(), static_cast<int>(Cells.size()), NumComp, static_cast<int>(Loops.size()));
	}
}
