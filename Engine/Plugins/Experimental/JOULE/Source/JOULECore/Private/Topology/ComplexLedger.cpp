// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Topology/ComplexLedger.h"
#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/ParallelSort.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Mesh/MeshQueries.h"
#include "JOULECore/Internal/JOULE/Topology/Dijkstra.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "JOULE/Core/JouleConfig.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <iomanip>
#include <iterator>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace JOULE
{
	int32 FindRootOf(std::vector<int32>& Parents, int32 X)
	{
		while (Parents[X] != X)
		{
			X = Parents[X] = Parents[Parents[X]];
		}

		return X;
	}

	void EmitComplexVizEvent(const FSurfaceFaceGraph& G, const std::vector<FUEdge>& Arcs,
	                         const FComplexLedger& Ledger, const FComplexAuditCounts& Audit,
	                         const Vec3& PMin, double Scale, int32 Res, int32 LatDepth,
	                         const char* Tag, FVizSink* Snk)
	{
		if (!Snk)
		{
			return;
		}

		const double FineW = static_cast<double>(Res) / (Scale * static_cast<double>(1 << LatDepth));

		std::ostringstream Ev;
		Ev << std::setprecision(9);
		Ev << "{\"t\":\"complex\",\"tag\":\"" << Tag << "\",\"seq\":" << Snk->NextSeq()
		   << ",\"pmin\":[" << PMin(0) << ',' << PMin(1) << ',' << PMin(2) << "],\"finew\":" << FineW
		   << ",\"audit1\":" << (Audit.ChiFine == Audit.ChiMesh ? "true" : "false")
		   << ",\"chi_fine\":" << Audit.ChiFine << ",\"chi_mesh\":" << Audit.ChiMesh
		   << ",\"nondisk\":" << Audit.NonDisk << ",\"defect\":" << Audit.Defect
		   << ",\"genus\":" << Audit.MeshGenus << ",\"nodes\":[";

		for (size_t i = 0; i < G.NodePos.size(); ++i)
		{
			Ev << (i ? "," : "") << G.NodePos[i](0) << ',' << G.NodePos[i](1) << ',' << G.NodePos[i](2);
		}

		Ev << "],\"segs\":[";
		for (size_t i = 0; i < G.Edges.size(); ++i)
		{
			Ev << (i ? "," : "") << G.Edges[i].A << ',' << G.Edges[i].B;
		}

		Ev << "],\"arcs\":[";
		for (size_t i = 0; i < Arcs.size(); ++i)
		{
			Ev << (i ? "," : "") << Arcs[i].U << ',' << Arcs[i].V;
		}

		Ev << "],\"gens\":[";
		for (size_t i = 0; i < Ledger.Tightened.size(); ++i)
		{
			const FComplexLedger::FGenerator& Gen = Ledger.Tightened[i];
			Ev << (i ? "," : "") << "{\"len\":" << Gen.Len
			   << ",\"cuttable\":" << (Gen.bCuttable ? "true" : "false") << ",\"edges\":[";
			for (size_t k = 0; k < Gen.SegEdges.size(); ++k)
			{
				Ev << (k ? "," : "") << Gen.SegEdges[k];
			}
			Ev << "]}";
		}

		Ev << "]}";
		Snk->Emit(Ev.str());
	}

	static const FArrSplit& SplitOfEnd(const std::vector<const FArrLocalSeg*>& SegOf, int64 Seq)
	{
		return (Seq & 1) ? SegOf[Seq >> 1]->SplitB : SegOf[Seq >> 1]->SplitA;
	}

	FSurfaceFaceGraph BuildSurfaceFaceArrangement(
	const FBuildContext& Ctx, const FMesh& Mesh,
	const Vec3& PMin, double Scale, int32 Res,
	int32 LatDepth,
	FComplexShadowData* OutShadow)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::BuildSurfaceFaceArrangement);

		FSurfaceFaceGraph G;
		const int32 NV = Mesh.NumVerts();

		if (NV == 0 || Mesh.NumFaces() == 0)
		{
			return G;
		}

		const double FineToVox = static_cast<double>(1 << LatDepth) / Res;
		const int32 MaxCell = (1 << LatDepth) - 1;

		// Vertices in fine-lattice coords (the grid planes are the integers here).
		std::vector<Vec3> Q(NV);
		for (int32 Vert = 0; Vert < NV; ++Vert)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				Q[Vert](k) = (Mesh.VRest(Vert, k) - PMin(k)) * Scale * FineToVox;
			}
		}

		std::unordered_set<uint64> BoundaryEdges;
		for (const FBoundaryLoop& Loop : BoundaryLoops(Mesh))
		{
			const size_t N = Loop.Verts.size();
			for (size_t i = 0; i < N; ++i)
			{
				BoundaryEdges.insert(PackUndirectedEdge(Loop.Verts[i], Loop.Verts[(i + 1) % N]));
			}
		}

		const auto PlanePack = [](int32 Ax, int32 K)
		{
			return (static_cast<int64>(Ax) << 32) | static_cast<uint32>(K);
		};
		
		using FNodeKey = std::array<int64, 4>;
		
		std::vector<int8> NodeKind;
		std::vector<FNodeKey> RawKeys;

		std::vector<int64> CtxTokens;
		std::vector<int64> CtxStart;
		
		const auto EdgeToken = [](const FUEdge& E)
		{
			return static_cast<int64>(PackDirectedEdge(E.U, E.V));
		};
		
		const auto TriToken = [](int32 Tri)
		{
			return (static_cast<int64>(1) << 62) | Tri;
		};

		struct FPendingEdge
		{
			int32 A   = -1;
			int32 B   = -1;
			int32 Tri = -1;
			FCutFace Face;
		};
		
		std::vector<FPendingEdge> Pending;

		const double TangencyCutoff = Ctx.Config.Partition.ArrTangencyCutoff;
		std::vector<std::vector<FArrLocalSeg>> SegsOfTri(Mesh.NumFaces());

		ParallelFor(Mesh.NumFaces(), [&](int32 Tri)
		{
			std::vector<FArrSplit> Splits;
			std::vector<FArrLocalSeg>& LocalSegs = SegsOfTri[Tri];
			const int32 Vi[3] = {Mesh.F(Tri, 0), Mesh.F(Tri, 1), Mesh.F(Tri, 2)};
			const Vec3 P[3] = {Q[Vi[0]], Q[Vi[1]], Q[Vi[2]]};
			
			const bool EdgeBnd[3] = {
				BoundaryEdges.count(PackUndirectedEdge(Vi[0], Vi[1])) != 0,
				BoundaryEdges.count(PackUndirectedEdge(Vi[1], Vi[2])) != 0,
				BoundaryEdges.count(PackUndirectedEdge(Vi[2], Vi[0])) != 0
			};

			Vec3 TriNormal = (P[1] - P[0]).cross(P[2] - P[0]);
			
			const double TriNormalLen = TriNormal.norm();
			if (TriNormalLen > GArrDegenerateNormal)
			{
				TriNormal /= TriNormalLen;
			}

			for (int32 Ax = 0; Ax < 3; ++Ax)
			{
				// Test against cutoff
				if (TriNormalLen > GArrDegenerateNormal && std::abs(TriNormal(Ax)) > TangencyCutoff)
				{
					continue;
				}

				const int32 B1 = (Ax + 1) % 3;
				const int32 B2 = (Ax + 2) % 3;
				const double Lo = std::min({P[0](Ax), P[1](Ax), P[2](Ax)});
				const double Hi = std::max({P[0](Ax), P[1](Ax), P[2](Ax)});
				const int32 KStart = static_cast<int32>(std::floor(Lo)) + 1;

				const int32 KEnd = static_cast<int32>(std::floor(Hi));

				for (int32 K = KStart; K <= KEnd; ++K)
				{
					Vec3 Cross[2];
					bool CrossBnd[2] = {false, false};
					FUEdge CrossEdge[2] = {{-1, -1}, {-1, -1}};
					FNodeKey CrossKey[2];
					int32 NumCross = 0;

					for (int32 TriEdge = 0; TriEdge < 3 && NumCross < 2; ++TriEdge)
					{
						const double Da = P[TriEdge](Ax) - static_cast<double>(K);
						const double Db = P[(TriEdge + 1) % 3](Ax) - static_cast<double>(K);

						if ((Da < 0.0) != (Db < 0.0))
						{
							const double T = std::clamp(Da / (Da - Db), 0.0, 1.0);
							const FUEdge Edge = MakeUEdge(Vi[TriEdge], Vi[(TriEdge + 1) % 3]);

							if (T < GArrVertexSnapT)
							{
								CrossKey[NumCross] = {0, Vi[TriEdge], 0, 0};
								Cross[NumCross] = P[TriEdge];
								CrossBnd[NumCross] = EdgeBnd[TriEdge] || Mesh.BoundaryVert[Vi[TriEdge]];
							}
							else if (T > 1.0 - GArrVertexSnapT)
							{
								CrossKey[NumCross] = {0, Vi[(TriEdge + 1) % 3], 0, 0};
								Cross[NumCross] = P[(TriEdge + 1) % 3];
								CrossBnd[NumCross] = EdgeBnd[TriEdge] || Mesh.BoundaryVert[Vi[(TriEdge + 1) % 3]];
							}
							else
							{
								CrossKey[NumCross] = {1, EdgeToken(Edge), PlanePack(Ax, K), 0};
								Cross[NumCross] = P[TriEdge] + T * (P[(TriEdge + 1) % 3] - P[TriEdge]);
								CrossBnd[NumCross] = EdgeBnd[TriEdge];
							}

							CrossEdge[NumCross] = Edge;
							++NumCross;
						}
					}

					if (NumCross != 2)
					{
						continue;
					}

					const bool bAlongEdge = CrossEdge[0] == CrossEdge[1];

					Splits.clear();
					Splits.push_back({0.0, CrossBnd[0], CrossEdge[0], CrossKey[0], EdgeToken(CrossEdge[0])});
					Splits.push_back({1.0, CrossBnd[1], CrossEdge[1], CrossKey[1], EdgeToken(CrossEdge[1])});

					const Vec3 D = Cross[1] - Cross[0];

					for (const int32 Bx : {B1, B2})
					{
						const double V0 = Cross[0](Bx);
						const double V1 = Cross[1](Bx);

						if (std::abs(V1 - V0) < GArrInPlaneEps)
						{
							continue;
						}

						const int32 MLo = static_cast<int32>(std::floor(std::min(V0, V1))) + 1;
						const int32 MHi = static_cast<int32>(std::ceil(std::max(V0, V1))) - 1;

						for (int32 M = MLo; M <= MHi; ++M)
						{
							const double S = (static_cast<double>(M) - V0) / (V1 - V0);
							if (S > GArrParamEps && S < 1.0 - GArrParamEps)
							{
								if (bAlongEdge)
								{
									Splits.push_back({S, false, {-1, -1},
									                  {1, EdgeToken(CrossEdge[0]), PlanePack(Bx, M), 0},
									                  EdgeToken(CrossEdge[0])});
								}
								else
								{
									const int64 PlaneA = PlanePack(Ax, K);
									const int64 PlaneB = PlanePack(Bx, M);
									Splits.push_back({S, false, {-1, -1},
									                  {2, Tri, std::min(PlaneA, PlaneB), std::max(PlaneA, PlaneB)},
									                  0});
								}
							}
						}
					}

					std::sort(Splits.begin(), Splits.end(), [](const FArrSplit& A, const FArrSplit& B)
		            {
			            return A.S < B.S;
		            });

					for (size_t i = 0; i + 1 < Splits.size(); ++i)
					{
						const double S0 = Splits[i].S;
						const double S1 = Splits[i + 1].S;

						if (S1 - S0 < GArrParamEps)
						{
							continue;
						}

						const Vec3 Mid = Cross[0] + (0.5 * (S0 + S1)) * D;

						FArrLocalSeg Seg;
						Seg.SplitA = Splits[i];
						Seg.SplitB = Splits[i + 1];
						Seg.Y0 = Cross[0] + S0 * D;
						Seg.Y1 = Cross[0] + S1 * D;
						Seg.Face.Depth = LatDepth;
						Seg.Face.Axis = Ax;
						Seg.Face.I[Ax] = K;
						Seg.Face.I[B1] = std::max(0, std::min(MaxCell, static_cast<int32>(std::floor(Mid(B1)))));
						Seg.Face.I[B2] = std::max(0, std::min(MaxCell, static_cast<int32>(std::floor(Mid(B2)))));
						LocalSegs.push_back(Seg);
					}
				}
			}
		});

		// Segment ends in registration order: triangle, then segment, then start before end
		std::vector<int64> SegBase(Mesh.NumFaces() + 1, 0);
		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			SegBase[Tri + 1] = SegBase[Tri] + static_cast<int64>(SegsOfTri[Tri].size());
		}

		const int64 SegCount = SegBase[Mesh.NumFaces()];
		std::vector<const FArrLocalSeg*> SegOf(SegCount);
		std::vector<int32> SegTri(SegCount);
		std::vector<FArrOccurrence> Occurrences(2 * SegCount);

		ParallelFor(Mesh.NumFaces(), [&](int32 Tri)
		{
			for (size_t i = 0; i < SegsOfTri[Tri].size(); ++i)
			{
				const int64 Seg = SegBase[Tri] + static_cast<int64>(i);
				SegOf[Seg] = &SegsOfTri[Tri][i];
				SegTri[Seg] = Tri;
				Occurrences[2 * Seg] = {SegsOfTri[Tri][i].SplitA.Key, 2 * Seg};
				Occurrences[2 * Seg + 1] = {SegsOfTri[Tri][i].SplitB.Key, 2 * Seg + 1};
			}
		});
		ParallelSort(Occurrences);

		// One node per key, numbered by its first occurrence as a serial registration would
		std::vector<FArrKeyRun> Runs;
		for (int64 Begin = 0; Begin < static_cast<int64>(Occurrences.size());)
		{
			int64 End = Begin + 1;
			while (End < static_cast<int64>(Occurrences.size()) && Occurrences[End].Key == Occurrences[Begin].Key)
			{
				++End;
			}

			Runs.push_back({Occurrences[Begin].Seq, Begin, End});
			Begin = End;
		}
		ParallelSort(Runs);

		const int32 NodeTotal = static_cast<int32>(Runs.size());
		G.NodePos.resize(NodeTotal);
		G.NodeOnBoundary.resize(NodeTotal);
		G.NodeMeshEdge.resize(NodeTotal);
		NodeKind.resize(NodeTotal);
		RawKeys.resize(NodeTotal);
		CtxStart.assign(NodeTotal + 1, 0);
		std::vector<int32> NodeOfEnd(2 * SegCount);

		ParallelFor(NodeTotal, [&](int32 Node)
		{
			const FArrKeyRun& Run = Runs[Node];
			const int64 First = Occurrences[Run.Begin].Seq;
			const FArrSplit& FirstSplit = SplitOfEnd(SegOf, First);

			G.NodePos[Node] = (First & 1) ? SegOf[First >> 1]->Y1 : SegOf[First >> 1]->Y0;
			G.NodeMeshEdge[Node] = FirstSplit.MeshEdge;
			NodeKind[Node] = static_cast<int8>(Occurrences[Run.Begin].Key[0]);
			RawKeys[Node] = Occurrences[Run.Begin].Key;

			bool bBoundary = false;
			int64 TokenCount = 0;
			for (int64 i = Run.Begin; i < Run.End; ++i)
			{
				const FArrSplit& Split = SplitOfEnd(SegOf, Occurrences[i].Seq);
				bBoundary = bBoundary || Split.bBoundary;
				if (G.NodeMeshEdge[Node].U < 0 && Split.MeshEdge.U >= 0)
				{
					G.NodeMeshEdge[Node] = Split.MeshEdge;
				}

				NodeOfEnd[Occurrences[i].Seq] = Node;
				TokenCount += (Split.CtxEdge != 0 ? 1 : 0) + 1;
			}

			G.NodeOnBoundary[Node] = bBoundary ? 1 : 0;
			CtxStart[Node + 1] = TokenCount;
		});

		for (int32 Node = 0; Node < NodeTotal; ++Node)
		{
			CtxStart[Node + 1] += CtxStart[Node];
		}

		CtxTokens.resize(CtxStart[NodeTotal]);
		ParallelFor(NodeTotal, [&](int32 Node)
		{
			int64 Out = CtxStart[Node];
			for (int64 i = Runs[Node].Begin; i < Runs[Node].End; ++i)
			{
				const int64 Seq = Occurrences[i].Seq;
				const FArrSplit& Split = SplitOfEnd(SegOf, Seq);
				if (Split.CtxEdge != 0)
				{
					CtxTokens[Out++] = Split.CtxEdge;
				}
				CtxTokens[Out++] = TriToken(SegTri[Seq >> 1]);
			}
		});

		Pending.reserve(SegCount);
		for (int64 Seg = 0; Seg < SegCount; ++Seg)
		{
			const int32 NA = NodeOfEnd[2 * Seg];
			const int32 NB = NodeOfEnd[2 * Seg + 1];

			if (NA != NB)
			{
				Pending.push_back({NA, NB, SegTri[Seg], SegOf[Seg]->Face});
			}
		}

		const int32 RawCount = static_cast<int32>(G.NodePos.size());
		std::vector<int32> Parent(RawCount);
		for (int32 i = 0; i < RawCount; ++i)
		{
			Parent[i] = i;
		}

		auto FindRoot = [&Parent](int32 X)
		{
			return FindRootOf(Parent, X);
		};

		// Write parents
		{
			std::vector<FMergeBucketEntry> Buckets(RawCount);
			ParallelFor(RawCount, [&Buckets, &G](int32 i)
			{
				Buckets[i] = {{std::llround(G.NodePos[i](0) * GArrMergeBucketScale),
				               std::llround(G.NodePos[i](1) * GArrMergeBucketScale),
				               std::llround(G.NodePos[i](2) * GArrMergeBucketScale)}, i};
			});
			ParallelSort(Buckets);

			auto SharesCtx = [&](int32 A, int32 B)
			{
				for (int64 i = CtxStart[A]; i < CtxStart[A + 1]; ++i)
				{
					for (int64 j = CtxStart[B]; j < CtxStart[B + 1]; ++j)
					{
						if (CtxTokens[i] == CtxTokens[j])
						{
							return true;
						}
					}
				}
					
				return false;
			};

			for (size_t Begin = 0; Begin < Buckets.size();)
			{
				size_t End = Begin + 1;
				while (End < Buckets.size() && Buckets[End].Key == Buckets[Begin].Key)
				{
					++End;
				}

				for (size_t i = Begin; i < End; ++i)
				{
					for (size_t j = i + 1; j < End; ++j)
					{
						if (SharesCtx(Buckets[i].Node, Buckets[j].Node))
						{
							const int32 Ra = FindRoot(Buckets[i].Node);
							const int32 Rb = FindRoot(Buckets[j].Node);
							if (Ra != Rb)
							{
								Parent[Ra] = Rb;
							}
						}
					}
				}

				Begin = End;
			}
		}

		std::vector<int32> RootOfRaw(RawCount);
		for (int32 i = 0; i < RawCount; ++i)
		{
			RootOfRaw[i] = FindRoot(i);
		}

		std::vector<int32> RootRep(RawCount, -1);
		for (int32 i = 0; i < RawCount; ++i)
		{
			const int32 Root = RootOfRaw[i];
			if (RootRep[Root] < 0 || NodeKind[i] < NodeKind[RootRep[Root]] || (NodeKind[i] == NodeKind[RootRep[Root]] && i < RootRep[Root]))
			{
				RootRep[Root] = i;
			}
		}

		for (int32 i = 0; i < RawCount; ++i)
		{
			const int32 Rep = RootRep[RootOfRaw[i]];
			if (i == Rep)
			{
				continue;
			}
			
			G.NodeOnBoundary[Rep] = G.NodeOnBoundary[Rep] || G.NodeOnBoundary[i];
			
			if (G.NodeMeshEdge[Rep].U < 0 && G.NodeMeshEdge[i].U >= 0)
			{
				G.NodeMeshEdge[Rep] = G.NodeMeshEdge[i];
			}
		}

		std::vector<int32> NewId(RawCount, -1);
		std::vector<Vec3> NewPos;
		std::vector<uint8> NewBoundary;
		std::vector<FUEdge> NewMeshEdge;

		NewPos.reserve(RawCount);
		NewBoundary.reserve(RawCount);
		NewMeshEdge.reserve(RawCount);
		for (int32 i = 0; i < RawCount; ++i)
		{
			const int32 Rep = RootRep[RootOfRaw[i]];
			if (NewId[Rep] < 0)
			{
				NewId[Rep] = static_cast<int32>(NewPos.size());
				NewPos.push_back(G.NodePos[Rep]);
				NewBoundary.push_back(G.NodeOnBoundary[Rep]);
				NewMeshEdge.push_back(G.NodeMeshEdge[Rep]);
			}
			NewId[i] = NewId[Rep];
		}

		G.NodePos = std::move(NewPos);
		G.NodeOnBoundary.assign(NewBoundary.begin(), NewBoundary.end());
		G.NodeMeshEdge = std::move(NewMeshEdge);

		// The first pending edge per canonical node pair wins
		constexpr uint64 NoPair = ~0ull;
		const int32 PendingCount = static_cast<int32>(Pending.size());
		std::vector<FEdgeSlot> PairSlots(PendingCount);
		ParallelFor(PendingCount, [&](int32 i)
		{
			const int32 A = NewId[Pending[i].A];
			const int32 B = NewId[Pending[i].B];
			const bool bValid = A != B && (G.NodePos[A] - G.NodePos[B]).norm() > GArrParamEps;
			PairSlots[i] = {bValid ? PackUndirectedEdge(A, B) : NoPair, i};
		});
		ParallelSort(PairSlots);

		std::vector<char> bFirst(PendingCount, 0);
		for (int32 i = 0; i < PendingCount; ++i)
		{
			if (PairSlots[i].Edge != NoPair && (i == 0 || PairSlots[i].Edge != PairSlots[i - 1].Edge))
			{
				bFirst[PairSlots[i].Slot] = 1;
			}
		}

		for (int32 i = 0; i < PendingCount; ++i)
		{
			if (!bFirst[i])
			{
				continue;
			}

			const FPendingEdge& PendingEdge = Pending[i];
			const int32 A = NewId[PendingEdge.A];
			const int32 B = NewId[PendingEdge.B];
			const double Length = (G.NodePos[A] - G.NodePos[B]).norm();

			const int32 Ei = static_cast<int32>(G.Edges.size());
			FArrEdge E;
			E.A = A;
			E.B = B;
			E.Face = PendingEdge.Face;
			E.Tri = PendingEdge.Tri;
			E.Length = Length;

			G.Edges.push_back(E);
		}

		// Incident edges per node in edge order
		const int32 CanonNodes = static_cast<int32>(G.NodePos.size());
		G.IncidentStart.assign(CanonNodes + 1, 0);
		for (const FArrEdge& E : G.Edges)
		{
			++G.IncidentStart[E.A + 1];
			++G.IncidentStart[E.B + 1];
		}
		for (int32 Node = 0; Node < CanonNodes; ++Node)
		{
			G.IncidentStart[Node + 1] += G.IncidentStart[Node];
		}

		G.IncidentEdges.resize(G.IncidentStart[CanonNodes]);
		std::vector<int32> IncidentCursor(G.IncidentStart.begin(), G.IncidentStart.end() - 1);
		for (int32 Ei = 0; Ei < static_cast<int32>(G.Edges.size()); ++Ei)
		{
			G.IncidentEdges[IncidentCursor[G.Edges[Ei].A]++] = Ei;
			G.IncidentEdges[IncidentCursor[G.Edges[Ei].B]++] = Ei;
		}

		if (OutShadow)
		{
			const int32 CanonCount = static_cast<int32>(G.NodePos.size());
			OutShadow->NodeKind.assign(CanonCount, 2);
			OutShadow->NodeVert.assign(CanonCount, -1);
			OutShadow->NodeEdgeKey.assign(CanonCount, FUEdge{-1, -1});

			for (int32 i = 0; i < RawCount; ++i)
			{
				if (RootRep[RootOfRaw[i]] != i)
				{
					continue;
				}

				const int32 Id = NewId[i];
				OutShadow->NodeKind[Id] = NodeKind[i];

				if (NodeKind[i] == 0)
				{
					OutShadow->NodeVert[Id] = static_cast<int32>(RawKeys[i][1]);
				}
				else if (NodeKind[i] == 1)
				{
					OutShadow->NodeEdgeKey[Id] = {static_cast<int32>(RawKeys[i][1] >> 32),
					                              static_cast<int32>(RawKeys[i][1] & 0xffffffff)};
				}
			}

			// A crossing merged into another node still lies on its own mesh edge
			for (int32 i = 0; i < RawCount; ++i)
			{
				if (NodeKind[i] != 1 || RootRep[RootOfRaw[i]] == i)
				{
					continue;
				}

				const int32 Id = NewId[i];
				const uint64 EdgeKey = static_cast<uint64>(RawKeys[i][1]);
				const FUEdge Edge = {UnpackEdgeLo(EdgeKey), UnpackEdgeHi(EdgeKey)};
				std::vector<FUEdge>& Merged = OutShadow->NodeMergedEdges[Id];
				if (!(Edge == OutShadow->NodeEdgeKey[Id]) && std::find(Merged.begin(), Merged.end(), Edge) == Merged.end())
				{
					Merged.push_back(Edge);
				}
			}

			OutShadow->VertNode.assign(Mesh.NumVerts(), -1);
			for (int32 RawNode = 0; RawNode < RawCount; ++RawNode)
			{
				if (RawKeys[RawNode][0] == 0)
				{
					OutShadow->VertNode[static_cast<int32>(RawKeys[RawNode][1])] = NewId[RootRep[RootOfRaw[RawNode]]];
				}
			}

			size_t TriBegin = 0;
			for (const FPendingEdge& PendingEdge : Pending)
			{
				if (OutShadow->TriSegs.size() > TriBegin && OutShadow->TriSegs[TriBegin][0] != PendingEdge.Tri)
				{
					TriBegin = OutShadow->TriSegs.size();
				}

				const int32 A = NewId[PendingEdge.A];
				const int32 B = NewId[PendingEdge.B];

				if (A == B || (G.NodePos[A] - G.NodePos[B]).norm() <= GArrParamEps)
				{
					continue;
				}

				const FUEdge Pair = MakeUEdge(A, B);
				const std::array<int32, 3> TriSeg = {PendingEdge.Tri, Pair.U, Pair.V};
				if (std::find(OutShadow->TriSegs.begin() + TriBegin, OutShadow->TriSegs.end(), TriSeg) == OutShadow->TriSegs.end())
				{
					OutShadow->TriSegs.push_back(TriSeg);
				}
			}
		}

		return G;
	}

	int64 VKey(int32 Vert)
	{
		return static_cast<int64>(Vert);
	}

	int64 NKey(int32 Node)
	{
		return (static_cast<int64>(1) << 40) | Node;
	}

	FPlanarEdge SortedPEdge(int64 A, int64 B)
	{
		return A < B ? FPlanarEdge{A, B} : FPlanarEdge{B, A};
	}

	void BuildMeshReference(const FMesh& Mesh, int32 NV, int32 NF, FComplexBuildScratch& S)
	{
		// Faces per undirected edge, the first two in face order
		std::vector<char> Used(NV, 0);
		std::vector<FEdgeSlot> Slots(3 * static_cast<size_t>(NF));
		for (int32 Tri = 0; Tri < NF; ++Tri)
		{
			for (int32 TriEdge = 0; TriEdge < 3; ++TriEdge)
			{
				const int32 A = Mesh.F(Tri, TriEdge);
				const int32 B = Mesh.F(Tri, (TriEdge + 1) % 3);
				Used[A] = 1;
				Slots[3 * Tri + TriEdge] = {PackUndirectedEdge(A, B), 3 * Tri + TriEdge};
			}
		}
		ParallelSort(Slots);

		S.EdgeTris.clear();
		for (size_t i = 0; i < Slots.size(); ++i)
		{
			if (i == 0 || Slots[i].Edge != Slots[i - 1].Edge)
			{
				S.EdgeTris.push_back({{UnpackEdgeLo(Slots[i].Edge), UnpackEdgeHi(Slots[i].Edge)}, {-1, -1, 0}});
			}

			std::array<int32, 3>& Use = S.EdgeTris.back().Use;
			if (Use[2] < 2)
			{
				Use[Use[2]] = Slots[i].Slot / 3;
			}
			++Use[2];
		}

		std::vector<int32> VParent(NV);
		for (int32 i = 0; i < NV; ++i)
		{
			VParent[i] = i;
		}
		auto FindV = [&VParent](int32 X) { return FindRootOf(VParent, X); };

		for (const FEdgeTriUse& Entry : S.EdgeTris)
		{
			const int32 Ra = FindV(Entry.Edge.U);
			const int32 Rb = FindV(Entry.Edge.V);
			if (Ra != Rb)
			{
				VParent[Ra] = Rb;
			}
		}

		std::vector<char> bCompRoot(NV, 0);
		for (int32 Tri = 0; Tri < NF; ++Tri)
		{
			bCompRoot[FindV(Mesh.F(Tri, 0))] = 1;
		}

		S.Loops = BoundaryLoops(Mesh);
		S.MeshComps = static_cast<int32>(std::count(bCompRoot.begin(), bCompRoot.end(), 1));
		S.MeshB = static_cast<int32>(S.Loops.size());
		S.MeshChi = static_cast<int32>(std::count(Used.begin(), Used.end(), 1)) - static_cast<int32>(S.EdgeTris.size()) + NF;
		S.MeshGenus = (2 * S.MeshComps - S.MeshChi - S.MeshB) / 2;
	}

	static FEdgeNodeSpan NodesOnEdge(const FComplexBuildScratch& S, const FUEdge& E)
	{
		const uint64 Key = PackUndirectedEdge(E.U, E.V);
		const auto It = std::lower_bound(S.NodeEdgeKeys.begin(), S.NodeEdgeKeys.end(), Key);
		if (It == S.NodeEdgeKeys.end() || *It != Key)
		{
			return {};
		}

		const size_t Index = static_cast<size_t>(It - S.NodeEdgeKeys.begin());

		return {S.NodeEdgeItems.data() + S.NodeEdgeStart[Index], S.NodeEdgeItems.data() + S.NodeEdgeStart[Index + 1]};
	}

	static const FSegPrRecord* FindSegPr(const FComplexBuildScratch& S, const FPlanarEdge& Pr)
	{
		const auto It = std::lower_bound(
			S.SegPrOf.begin(),
			S.SegPrOf.end(),
			Pr,
			[](const FSegPrRecord& R, const FPlanarEdge& K) { return R.Sub < K; }
		);

		return It != S.SegPrOf.end() && It->Sub == Pr ? &*It : nullptr;
	}

	static void SortSegPrOf(std::vector<FSegPrRecord>& Records)
	{
		ParallelSort(Records);

		// First registration per sub-edge wins
		const auto Last = std::unique(
			Records.begin(),
			Records.end(),
			[](const FSegPrRecord& X, const FSegPrRecord& Y) { return X.Sub == Y.Sub; }
		);
		Records.erase(Last, Records.end());
	}

	void BuildNodeRegistry(const FMesh& Mesh, const FSurfaceFaceGraph& G,
	                       const FComplexShadowData& Shadow, const std::vector<Vec3>& Q,
	                       FComplexBuildScratch& S)
	{
		const int32 NodeCount = static_cast<int32>(G.NodePos.size());

		// Crossings on their own mesh edge, and on the edges of crossings merged into them
		std::vector<FEdgeNodeEntry> OwnEdge(NodeCount);
		std::vector<char> bOwnEdge(NodeCount, 0);
		ParallelFor(NodeCount, [&](int32 Node)
		{
			if (Shadow.NodeKind[Node] != 1 || Shadow.NodeEdgeKey[Node].U < 0)
			{
				return;
			}

			const FUEdge E = Shadow.NodeEdgeKey[Node];
			const Vec3 D = Q[E.V] - Q[E.U];
			const double L2 = D.squaredNorm();
			const double T = L2 > 0.0 ? (G.NodePos[Node] - Q[E.U]).dot(D) / L2 : 0.0;

			OwnEdge[Node] = {PackUndirectedEdge(E.U, E.V), {T, Node}};
			bOwnEdge[Node] = 1;
		});

		std::vector<FEdgeNodeEntry> Entries;
		Entries.reserve(NodeCount);
		for (int32 Node = 0; Node < NodeCount; ++Node)
		{
			if (bOwnEdge[Node])
			{
				Entries.push_back(OwnEdge[Node]);
			}
		}

		for (const auto& [Node, Edges] : Shadow.NodeMergedEdges)
		{
			for (const FUEdge& E : Edges)
			{
				const Vec3 D = Q[E.V] - Q[E.U];
				const double L2 = D.squaredNorm();
				const double T = L2 > 0.0 ? (G.NodePos[Node] - Q[E.U]).dot(D) / L2 : 0.0;

				Entries.push_back({PackUndirectedEdge(E.U, E.V), {T, Node}});
			}
		}

		std::vector<FEdgeNodeKey> Registered(Entries.size());
		for (size_t i = 0; i < Entries.size(); ++i)
		{
			Registered[i] = {Entries[i].Edge, Entries[i].Item.Node, -1};
		}
		ParallelSort(Registered);

		const auto PKeyOf = [&Shadow](int32 Node)
		{
			return Shadow.NodeKind[Node] == 0 ? VKey(Shadow.NodeVert[Node]) : NKey(Node);
		};

		const int32 EdgeCount = static_cast<int32>(G.Edges.size());
		S.SegSeenKeys.resize(EdgeCount);
		S.SegPrOf.clear();
		S.SegPrOf.reserve(EdgeCount);
		for (int32 Ei = 0; Ei < EdgeCount; ++Ei)
		{
			const FArrEdge& ArrEdge = G.Edges[Ei];
			S.SegSeenKeys[Ei] = PackUndirectedEdge(ArrEdge.A, ArrEdge.B);

			const int64 Ka = PKeyOf(ArrEdge.A);
			const int64 Kb = PKeyOf(ArrEdge.B);
			if (Ka != Kb)
			{
				S.SegPrOf.push_back({SortedPEdge(Ka, Kb), MakeUEdge(ArrEdge.A, ArrEdge.B), -1, Ei});
			}
		}
		ParallelSort(S.SegSeenKeys);
		S.SegSeenKeys.erase(std::unique(S.SegSeenKeys.begin(), S.SegSeenKeys.end()), S.SegSeenKeys.end());

		S.TriSegsOf.assign(Mesh.NumFaces(), {});
		for (const std::array<int32, 3>& TriSeg : Shadow.TriSegs)
		{
			S.TriSegsOf[TriSeg[0]].push_back({TriSeg[1], TriSeg[2]});
		}

		// Segment nodes found lying on a side of their triangle, unless already registered there
		std::vector<std::vector<FEdgeNodeEntry>> FoundOfTri(Mesh.NumFaces());
		ParallelFor(Mesh.NumFaces(), [&](int32 Tri)
		{
			for (const FTriSeg& Seg : S.TriSegsOf[Tri])
			{
				for (const int32 Node : {Seg.NodeA, Seg.NodeB})
				{
					// Corner-keyed: already a chain endpoint
					if (Shadow.NodeKind[Node] == 0)
					{
						continue;
					}

					const Vec3& P = G.NodePos[Node];

					for (int32 TriEdge = 0; TriEdge < 3; ++TriEdge)
					{
						const FUEdge Me = MakeUEdge(Mesh.F(Tri, TriEdge), Mesh.F(Tri, (TriEdge + 1) % 3));
						const FEdgeNodeKey Probe = {PackUndirectedEdge(Me.U, Me.V), Node, -1};
						const auto Reg = std::lower_bound(Registered.begin(), Registered.end(), Probe);
						if (Reg != Registered.end() && Reg->Edge == Probe.Edge && Reg->Node == Node)
						{
							continue;
						}

						const Vec3 D = Q[Me.V] - Q[Me.U];
						const double L2 = D.squaredNorm();
						if (L2 <= 0.0)
						{
							continue;
						}

						const double T = (P - Q[Me.U]).dot(D) / L2;
						if (T < -GArrParamEps || T > 1.0 + GArrParamEps)
						{
							continue;
						}

						const Vec3 Perp = (P - Q[Me.U]) - T * D;
						if (Perp.squaredNorm() > GArrOnEdgeRelTol2 * L2)
						{
							continue;
						}

						FoundOfTri[Tri].push_back({Probe.Edge, {T, Node}});
					}
				}
			}
		});

		// The first triangle to find a node on an edge registers it
		std::vector<FEdgeNodeKey> Found;
		std::vector<FEdgeNodeEntry> FoundEntries;
		for (int32 Tri = 0; Tri < Mesh.NumFaces(); ++Tri)
		{
			for (const FEdgeNodeEntry& Entry : FoundOfTri[Tri])
			{
				Found.push_back({Entry.Edge, Entry.Item.Node, static_cast<int32>(FoundEntries.size())});
				FoundEntries.push_back(Entry);
			}
		}
		ParallelSort(Found);
		for (size_t i = 0; i < Found.size(); ++i)
		{
			if (i == 0 || Found[i].Edge != Found[i - 1].Edge || Found[i].Node != Found[i - 1].Node)
			{
				Entries.push_back(FoundEntries[Found[i].Tri]);
			}
		}

		// Nodes per carrying edge by parameter
		ParallelSort(Entries);
		S.NodeEdgeKeys.clear();
		S.NodeEdgeStart.clear();
		S.NodeEdgeItems.resize(Entries.size());
		for (size_t i = 0; i < Entries.size(); ++i)
		{
			if (i == 0 || Entries[i].Edge != Entries[i - 1].Edge)
			{
				S.NodeEdgeKeys.push_back(Entries[i].Edge);
				S.NodeEdgeStart.push_back(static_cast<int32>(i));
			}
			S.NodeEdgeItems[i] = Entries[i].Item;
		}
		S.NodeEdgeStart.push_back(static_cast<int32>(Entries.size()));
	}

	struct FKeyPos
	{
		/** Planar key of the point */
		int64 Key = 0;

		/** In-plane position */
		std::array<double, 2> P = {0.0, 0.0};
	};

	struct FKeyAngle
	{
		/** Neighbor key */
		int64 Key = 0;

		/** Direction from the center */
		double Angle = 0.0;
	};

	struct FHalfEdgeNext
	{
		/** Arriving half-edge */
		FPlanarEdge From;

		/** Half-edge leaving the head of From */
		FPlanarEdge To;
	};

	static std::array<double, 2>* FindPos(std::vector<FKeyPos>& Pos2, int64 Key)
	{
		const auto It = std::lower_bound(Pos2.begin(), Pos2.end(), Key, [](const FKeyPos& E, int64 K) { return E.Key < K; });

		return It != Pos2.end() && It->Key == Key ? &It->P : nullptr;
	}

	static void SetPos(std::vector<FKeyPos>& Pos2, int64 Key, const std::array<double, 2>& P)
	{
		const auto It = std::lower_bound(Pos2.begin(), Pos2.end(), Key, [](const FKeyPos& E, int64 K) { return E.Key < K; });
		if (It != Pos2.end() && It->Key == Key)
		{
			It->P = P;
			return;
		}

		Pos2.insert(It, {Key, P});
	}

	static std::array<double, 2> ToPlane(const Vec3& P0, const Vec3& U, const Vec3& W, const Vec3& P)
	{
		const Vec3 D = P - P0;

		return std::array<double, 2>{D.dot(U), D.dot(W)};
	}

	static void TraceTriSubfaces(const FMesh& Mesh, const FSurfaceFaceGraph& G, const FComplexShadowData& Shadow,
	                             const std::vector<Vec3>& Q, const FComplexBuildScratch& S, int32 Tri, FTriSubfaces& Out)
	{
		const auto PKeyOf = [&Shadow](int32 Node)
		{
			return Shadow.NodeKind[Node] == 0 ? VKey(Shadow.NodeVert[Node]) : NKey(Node);
		};

		const int32 Vi[3] = {Mesh.F(Tri, 0), Mesh.F(Tri, 1), Mesh.F(Tri, 2)};
		const Vec3 P0 = Q[Vi[0]];
		const Vec3 E1 = Q[Vi[1]] - P0;
		const Vec3 E2 = Q[Vi[2]] - P0;
		const Vec3 Nrm = E1.cross(E2);

		if (Nrm.norm() < GComplexDegenerateNormal)
		{
			Out.bDegenerate = true;
			return;
		}

		const Vec3 U = E1 / E1.norm();
		Vec3 W = Nrm.cross(U);
		W /= W.norm();

		std::vector<FKeyPos> Pos2;
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			SetPos(Pos2, VKey(Vi[Corner]), ToPlane(P0, U, W, Q[Vi[Corner]]));
		}

		std::vector<FPlanarEdge> Pedges;
		std::array<std::vector<int64>, 3> SideChains;
		for (int32 TriEdge = 0; TriEdge < 3; ++TriEdge)
		{
			const int32 A = Vi[TriEdge];
			const int32 B = Vi[(TriEdge + 1) % 3];
			const FUEdge Me = MakeUEdge(A, B);

			std::vector<int64>& Keys = SideChains[TriEdge];
			Keys.push_back(VKey(A));

			const FEdgeNodeSpan Lst = NodesOnEdge(S, Me);
			if (!Lst.empty())
			{
				if (A == Me.U)
				{
					for (const FEdgeNode& TN : Lst)
					{
						Keys.push_back(PKeyOf(TN.Node));
						SetPos(Pos2, PKeyOf(TN.Node), ToPlane(P0, U, W, G.NodePos[TN.Node]));
					}
				}
				else
				{
					for (auto It = Lst.rbegin(); It != Lst.rend(); ++It)
					{
						Keys.push_back(PKeyOf(It->Node));
						SetPos(Pos2, PKeyOf(It->Node), ToPlane(P0, U, W, G.NodePos[It->Node]));
					}
				}
			}

			Keys.push_back(VKey(B));

			for (size_t i = 0; i + 1 < Keys.size(); ++i)
			{
				if (Keys[i] != Keys[i + 1])
				{
					Pedges.push_back(SortedPEdge(Keys[i], Keys[i + 1]));
				}
			}
		}

		for (const FTriSeg& Seg : S.TriSegsOf[Tri])
		{
			const int64 Ka = PKeyOf(Seg.NodeA);
			const int64 Kb = PKeyOf(Seg.NodeB);
			if (Ka == Kb)
			{
				continue;
			}

			if (!FindPos(Pos2, Ka))
			{
				SetPos(Pos2, Ka, ToPlane(P0, U, W, G.NodePos[Seg.NodeA]));
			}

			if (!FindPos(Pos2, Kb))
			{
				SetPos(Pos2, Kb, ToPlane(P0, U, W, G.NodePos[Seg.NodeB]));
			}

			bool bPlaced = false;
			for (const std::vector<int64>& Chain : SideChains)
			{
				const auto ItA = std::find(Chain.begin(), Chain.end(), Ka);
				const auto ItB = std::find(Chain.begin(), Chain.end(), Kb);
				if (ItA == Chain.end() || ItB == Chain.end())
				{
					continue;
				}

				int32 Ia = static_cast<int32>(ItA - Chain.begin());
				int32 Ib = static_cast<int32>(ItB - Chain.begin());
				if (Ia > Ib)
				{
					std::swap(Ia, Ib);
				}

				for (int32 i = Ia; i < Ib; ++i)
				{
					if (Chain[i] == Chain[i + 1])
					{
						continue;
					}

					const FPlanarEdge Sub = SortedPEdge(Chain[i], Chain[i + 1]);
					Pedges.push_back(Sub);
					Out.SegPr.push_back({Sub, MakeUEdge(Seg.NodeA, Seg.NodeB)});
				}

				bPlaced = true;
				break;
			}

			if (!bPlaced)
			{
				Pedges.push_back(SortedPEdge(Ka, Kb));
			}
		}

		std::sort(Pedges.begin(), Pedges.end());
		Pedges.erase(std::unique(Pedges.begin(), Pedges.end()), Pedges.end());

		const std::array<double, 2> A2 = *FindPos(Pos2, VKey(Vi[0]));
		const std::array<double, 2> B2 = *FindPos(Pos2, VKey(Vi[1]));
		const std::array<double, 2> C2 = *FindPos(Pos2, VKey(Vi[2]));
		if ((B2[0] - A2[0]) * (C2[1] - A2[1]) - (B2[1] - A2[1]) * (C2[0] - A2[0]) < 0.0)
		{
			for (FKeyPos& Point : Pos2)
			{
				Point.P[1] = -Point.P[1];
			}
		}

		// Center -> neighbors, grouped by center in key order, each group in insertion order
		std::vector<FPlanarEdge> Adj;
		Adj.reserve(2 * Pedges.size());
		for (const FPlanarEdge& Pedge : Pedges)
		{
			Adj.push_back({Pedge.A, Pedge.B});
			Adj.push_back({Pedge.B, Pedge.A});
		}
		std::stable_sort(Adj.begin(), Adj.end(), [](const FPlanarEdge& X, const FPlanarEdge& Y) { return X.A < Y.A; });

		std::vector<FHalfEdgeNext> NextHE;
		NextHE.reserve(Adj.size());
		std::vector<FKeyAngle> Neighbors;
		int32 CenterCount = 0;
		for (size_t Begin = 0; Begin < Adj.size();)
		{
			const int64 CenterKey = Adj[Begin].A;
			size_t End = Begin;
			while (End < Adj.size() && Adj[End].A == CenterKey)
			{
				++End;
			}

			const std::array<double, 2> C = *FindPos(Pos2, CenterKey);
			Neighbors.clear();
			for (size_t i = Begin; i < End; ++i)
			{
				const std::array<double, 2>& Pn = *FindPos(Pos2, Adj[i].B);
				Neighbors.push_back({Adj[i].B, std::atan2(Pn[1] - C[1], Pn[0] - C[0])});
			}

			std::sort(Neighbors.begin(), Neighbors.end(), [](const FKeyAngle& Ma, const FKeyAngle& Mb) { return Ma.Angle < Mb.Angle; });

			const int32 Deg = static_cast<int32>(Neighbors.size());
			for (int32 i = 0; i < Deg; ++i)
			{
				// Next half-edge after arriving m->k: leave along the CW-previous neighbor of m
				NextHE.push_back({{Neighbors[i].Key, CenterKey}, {CenterKey, Neighbors[(i - 1 + Deg) % Deg].Key}});
			}

			++CenterCount;
			Begin = End;
		}

		std::sort(NextHE.begin(), NextHE.end(), [](const FHalfEdgeNext& X, const FHalfEdgeNext& Y) { return X.From < Y.From; });

		std::vector<char> Visited(NextHE.size(), 0);
		std::vector<FPlanarEdge> Orbit;
		int32 NOrbits = 0;
		for (size_t Start = 0; Start < NextHE.size(); ++Start)
		{
			if (Visited[Start])
			{
				continue;
			}

			Orbit.clear();
			size_t H = Start;
			while (!Visited[H])
			{
				Visited[H] = 1;
				Orbit.push_back(NextHE[H].From);
				const FPlanarEdge& To = NextHE[H].To;
				H = static_cast<size_t>(std::lower_bound(NextHE.begin(), NextHE.end(), To,
				                                         [](const FHalfEdgeNext& E, const FPlanarEdge& K) { return E.From < K; }) - NextHE.begin());
			}

			++NOrbits;

			double Sa = 0.0;
			for (size_t i = 0; i < Orbit.size(); ++i)
			{
				const std::array<double, 2>& Pa = *FindPos(Pos2, Orbit[i].A);
				const std::array<double, 2>& Pb = *FindPos(Pos2, Orbit[(i + 1) % Orbit.size()].A);
				Sa += Pa[0] * Pb[1] - Pb[0] * Pa[1];
			}

			// Outer face?
			if (Sa <= 0.0)
			{
				continue;
			}

			for (const FPlanarEdge& He : Orbit)
			{
				Out.OrbitEdges.push_back(SortedPEdge(He.A, He.B));
			}
			Out.OrbitEnds.push_back(static_cast<int32>(Out.OrbitEdges.size()));
		}

		Out.bBadEuler = CenterCount - static_cast<int32>(Pedges.size()) + NOrbits != 2;
	}

	void TracePlanarSubfaces(const FMesh& Mesh, const FSurfaceFaceGraph& G,
	                         const FComplexShadowData& Shadow, const std::vector<Vec3>& Q,
	                         int32 NF, FComplexBuildScratch& S)
	{
		std::vector<FTriSubfaces> PerTri(NF);
		ParallelFor(NF, [&](int32 Tri)
		{
			TraceTriSubfaces(Mesh, G, Shadow, Q, S, Tri, PerTri[Tri]);
		});

		// Subface ids and fine-edge slots in triangle order, as a serial trace hands them out
		std::vector<int32> FidBase(NF + 1, 0);
		std::vector<int32> UseBase(NF + 1, 0);
		for (int32 Tri = 0; Tri < NF; ++Tri)
		{
			const FTriSubfaces& Local = PerTri[Tri];
			S.DegenTris += Local.bDegenerate ? 1 : 0;
			S.BadEulerTris += Local.bBadEuler ? 1 : 0;
			FidBase[Tri + 1] = FidBase[Tri] + static_cast<int32>(Local.OrbitEnds.size());
			UseBase[Tri + 1] = UseBase[Tri] + static_cast<int32>(Local.OrbitEdges.size());

			// A triangle sees the registrations of every triangle up to itself
			for (const FSegPrEntry& Entry : Local.SegPr)
			{
				S.SegPrOf.push_back({Entry.Sub, Entry.Seg, Tri, static_cast<int32>(&Entry - Local.SegPr.data())});
			}
		}

		SortSegPrOf(S.SegPrOf);

		S.SubfaceCount = FidBase[NF];
		S.RParent.resize(S.SubfaceCount);
		for (int32 Subface = 0; Subface < S.SubfaceCount; ++Subface)
		{
			S.RParent[Subface] = Subface;
		}

		S.FaceUse.resize(UseBase[NF]);
		S.Intervals.resize(UseBase[NF]);
		S.IntervalStart.assign(UseBase.begin(), UseBase.end() - 1);
		S.IntervalEnd.assign(NF, 0);
		std::vector<std::vector<FFlankEntry>> FlanksOfTri(NF);

		ParallelFor(NF, [&](int32 Tri)
		{
			const FTriSubfaces& Local = PerTri[Tri];
			int32 Fid = FidBase[Tri];
			int32 Use = UseBase[Tri];
			int32 Begin = 0;
			for (const int32 End : Local.OrbitEnds)
			{
				for (int32 i = Begin; i < End; ++i, ++Use)
				{
					const FPlanarEdge& Pr = Local.OrbitEdges[i];
					S.FaceUse[Use] = {Pr, Fid};
					S.Intervals[Use] = {Pr, Fid};

					const FSegPrRecord* SegPr = FindSegPr(S, Pr);
					if (SegPr && SegPr->Tri <= Tri)
					{
						FlanksOfTri[Tri].push_back({SegPr->Seg, Fid});
					}
				}

				++Fid;
				Begin = End;
			}

			// A fine edge shared by two subfaces keeps the later one
			const auto First = S.Intervals.begin() + UseBase[Tri];
			const auto Last = S.Intervals.begin() + UseBase[Tri + 1];
			std::stable_sort(First, Last, [](const FIntervalEntry& X, const FIntervalEntry& Y) { return X.PEdge < Y.PEdge; });

			auto Out = First;
			for (auto It = First; It != Last; ++It)
			{
				if (std::next(It) != Last && std::next(It)->PEdge == It->PEdge)
				{
					continue;
				}

				*Out++ = *It;
			}
			S.IntervalEnd[Tri] = static_cast<int32>(Out - S.Intervals.begin());
		});

		for (const std::vector<FFlankEntry>& Flanks : FlanksOfTri)
		{
			S.SegFlanks.insert(S.SegFlanks.end(), Flanks.begin(), Flanks.end());
		}
		ParallelSort(S.SegFlanks);
	}

	static int32 IntervalSubface(const FComplexBuildScratch& S, int32 Tri, const FPlanarEdge& Pr)
	{
		const auto First = S.Intervals.begin() + S.IntervalStart[Tri];
		const auto Last = S.Intervals.begin() + S.IntervalEnd[Tri];
		const auto It = std::lower_bound(First, Last, Pr, [](const FIntervalEntry& E, const FPlanarEdge& K) { return E.PEdge < K; });

		return It != Last && It->PEdge == Pr ? It->Subface : -1;
	}

	void GlueRegions(FComplexBuildScratch& S)
	{
		auto FindR = [&RParent = S.RParent](int32 X) { return FindRootOf(RParent, X); };

		// Subface pairs to glue per mesh edge, found in parallel and joined in edge order
		const int32 EntryCount = static_cast<int32>(S.EdgeTris.size());
		std::vector<std::vector<FGluePair>> PairsOfEntry(EntryCount);
		std::vector<int32> FailsOfEntry(EntryCount, 0);
		ParallelFor(EntryCount, [&](int32 EntryIndex)
		{
			const FEdgeTriUse& Entry = S.EdgeTris[EntryIndex];
			const FUEdge& MeshEdge = Entry.Edge;
			const std::array<int32, 3>& TriUse = Entry.Use;
			if (TriUse[2] != 2)
			{
				return;
			}

			const FUEdge Me = MeshEdge;
			std::vector<int64> Keys;
			Keys.push_back(VKey(Me.U));

			for (const FEdgeNode& TN : NodesOnEdge(S, Me))
			{
				Keys.push_back(NKey(TN.Node));
			}

			Keys.push_back(VKey(Me.V));

			for (size_t i = 0; i + 1 < Keys.size(); ++i)
			{
				if (Keys[i] == Keys[i + 1])
				{
					continue;
				}

				const FPlanarEdge Pr = SortedPEdge(Keys[i], Keys[i + 1]);
				if (FindSegPr(S, Pr))
				{
					continue;
				}

				const int32 F1 = IntervalSubface(S, TriUse[0], Pr);
				const int32 F2 = IntervalSubface(S, TriUse[1], Pr);
				if (F1 < 0 || F2 < 0)
				{
					++FailsOfEntry[EntryIndex];
					continue;
				}

				PairsOfEntry[EntryIndex].push_back({F1, F2});
			}
		});

		for (int32 EntryIndex = 0; EntryIndex < EntryCount; ++EntryIndex)
		{
			S.LookupFail += FailsOfEntry[EntryIndex];
			for (const FGluePair& Pair : PairsOfEntry[EntryIndex])
			{
				++S.GlueCount;

				const int32 R1 = FindR(Pair.A);
				const int32 R2 = FindR(Pair.B);

				if (R1 != R2)
				{
					S.RParent[R1] = R2;
				}
			}
		}
	}

	void WalkBoundaryArcs(const FComplexShadowData& Shadow, FComplexBuildScratch& S)
	{
		auto FindR = [&RParent = S.RParent](int32 X) { return FindRootOf(RParent, X); };
		const auto PKeyOf = [&Shadow](int32 Node)
		{
			return Shadow.NodeKind[Node] == 0 ? VKey(Shadow.NodeVert[Node]) : NKey(Node);
		};

		for (const FBoundaryLoop& Loop : S.Loops)
		{
			const size_t N = Loop.Verts.size();
			std::vector<FLoopEvent> Events;
			for (size_t i = 0; i < N; ++i)
			{
				const int32 A = Loop.Verts[i];
				const int32 B = Loop.Verts[(i + 1) % N];

				if (A < static_cast<int32>(Shadow.VertNode.size()) && Shadow.VertNode[A] >= 0)
				{
					Events.push_back({'n', Shadow.VertNode[A]});
				}

				const FUEdge Me = MakeUEdge(A, B);
				const auto EdgeUse = std::lower_bound(
					S.EdgeTris.begin(),
					S.EdgeTris.end(),
					Me,
					[](const FEdgeTriUse& E, const FUEdge& K) { return E.Edge < K; }
				);
				if (EdgeUse == S.EdgeTris.end() || !(EdgeUse->Edge == Me))
				{
					continue;
				}

				const int32 Tri = EdgeUse->Use[0];

				std::vector<int64> Keys;
				std::vector<int32> Ids;
				Keys.push_back(VKey(A));
				Ids.push_back(-1);

				const FEdgeNodeSpan Lst = NodesOnEdge(S, Me);
				if (!Lst.empty())
				{
					if (A == Me.U)
					{
						for (const FEdgeNode& TN : Lst)
						{
							Keys.push_back(PKeyOf(TN.Node));
							Ids.push_back(TN.Node);
						}
					}
					else
					{
						for (auto It = Lst.rbegin(); It != Lst.rend(); ++It)
						{
							Keys.push_back(PKeyOf(It->Node));
							Ids.push_back(It->Node);
						}
					}
				}

				Keys.push_back(VKey(B));
				Ids.push_back(-1);

				for (size_t k = 0; k + 1 < Keys.size(); ++k)
				{
					if (Keys[k] != Keys[k + 1])
					{
						const FPlanarEdge Pr = SortedPEdge(Keys[k], Keys[k + 1]);
						const int32 Fid = IntervalSubface(S, Tri, Pr);
						if (Fid >= 0)
						{
							Events.push_back({'r', FindR(Fid)});
						}
					}

					if (Ids[k + 1] >= 0)
					{
						Events.push_back({'n', Ids[k + 1]});
					}
				}
			}

			std::vector<int32> NodeEvents;
			for (int32 i = 0; i < static_cast<int32>(Events.size()); ++i)
			{
				if (Events[i].Kind == 'n')
				{
					NodeEvents.push_back(i);
				}
			}

			if (NodeEvents.empty())
			{
				++S.InvisibleLoops;
				continue;
			}

			const int32 Li = S.VisLoops++;
			std::set<FUEdge> SeenArc;
			const int32 M = static_cast<int32>(Events.size());

			for (size_t j = 0; j < NodeEvents.size(); ++j)
			{
				const int32 I0 = NodeEvents[j];
				const int32 I1 = NodeEvents[(j + 1) % NodeEvents.size()];
				const int32 A = Events[I0].Id;
				const int32 B = Events[I1].Id;

				int32 Reg = -1;
				for (int32 k = (I0 + 1) % M; k != I1 && Reg < 0; k = (k + 1) % M)
				{
					if (Events[k].Kind == 'r')
					{
						Reg = Events[k].Id;
					}
				}

				if (A == B || Reg < 0)
				{
					continue;
				}

				const FUEdge Pr = MakeUEdge(A, B);

				if (std::binary_search(S.SegSeenKeys.begin(), S.SegSeenKeys.end(), PackUndirectedEdge(Pr.U, Pr.V)))
				{
					S.LipHole.emplace(Pr, Li);
					continue;
				}

				if (SeenArc.insert(Pr).second)
				{
					S.Arcs.push_back(Pr);
					S.ArcLoop.push_back(Li);
					S.ArcRegion.push_back(Reg);
				}
			}
		}
	}

	void EmitLedgerViz(const FSurfaceFaceGraph& G, const FComplexBuildScratch& S,
	                   const FComplexLedger& Ledger, const Vec3& PMin, double Scale,
	                   int32 Res, int32 LatDepth, const char* Tag, FVizSink* Sink)
	{
		EmitComplexVizEvent(G, S.Arcs, Ledger, S.Audit, PMin, Scale, Res, LatDepth, Tag, Sink);
	}

	bool AuditComplex(const FSurfaceFaceGraph& G, FComplexBuildScratch& S, FComplexLedger& Ledger,
	                  const Vec3& PMin, double Scale, int32 Res, int32 LatDepth,
	                  const char* Tag, FVizSink* Sink)
	{
		std::vector<int32> RootOf(S.SubfaceCount);
		for (int32 Subface = 0; Subface < S.SubfaceCount; ++Subface)
		{
			RootOf[Subface] = FindRootOf(S.RParent, Subface);
		}

		// Distinct fine edges and verts, overall and per region, by sort and count
		std::vector<FPlanarEdge> FineEdges;
		std::vector<int64> FineVerts;
		std::vector<FRegionEdge> RegionEdges;
		std::vector<FRegionVert> RegionVerts;
		FineEdges.reserve(S.FaceUse.size());
		FineVerts.reserve(2 * S.FaceUse.size());
		RegionEdges.reserve(S.FaceUse.size());
		RegionVerts.reserve(2 * S.FaceUse.size());

		for (const FFaceUse& Use : S.FaceUse)
		{
			const int32 R = RootOf[Use.Subface];
			FineEdges.push_back(Use.PEdge);
			FineVerts.push_back(Use.PEdge.A);
			FineVerts.push_back(Use.PEdge.B);
			RegionEdges.push_back({R, Use.PEdge});
			RegionVerts.push_back({R, Use.PEdge.A});
			RegionVerts.push_back({R, Use.PEdge.B});
		}

		constexpr int32 SortCount = 4;
		ParallelFor(SortCount, [&](int32 Which)
		{
			switch (Which)
			{
			case 0:
				ParallelSort(FineEdges);
				break;
			case 1:
				ParallelSort(FineVerts);
				break;
			case 2:
				ParallelSort(RegionEdges);
				break;
			default:
				ParallelSort(RegionVerts);
				break;
			}
		});

		const int32 FineEdgeCount = static_cast<int32>(std::unique(FineEdges.begin(), FineEdges.end()) - FineEdges.begin());
		const int32 FineVertCount = static_cast<int32>(std::unique(FineVerts.begin(), FineVerts.end()) - FineVerts.begin());
		RegionEdges.erase(std::unique(RegionEdges.begin(), RegionEdges.end()), RegionEdges.end());
		RegionVerts.erase(std::unique(RegionVerts.begin(), RegionVerts.end()), RegionVerts.end());

		std::vector<int32> FacesOfRoot(S.SubfaceCount, 0);
		std::vector<int32> ChiOfRoot(S.SubfaceCount, 0);
		for (int32 Subface = 0; Subface < S.SubfaceCount; ++Subface)
		{
			++FacesOfRoot[RootOf[Subface]];
			++ChiOfRoot[RootOf[Subface]];
		}
		for (const FRegionEdge& Entry : RegionEdges)
		{
			--ChiOfRoot[Entry.Region];
		}
		for (const FRegionVert& Entry : RegionVerts)
		{
			++ChiOfRoot[Entry.Region];
		}

		int32 NonDisk     = 0;
		int32 TotalDefect = 0;
		for (int32 Root = 0; Root < S.SubfaceCount; ++Root)
		{
			if (FacesOfRoot[Root] == 0)
			{
				continue;
			}

			S.RegionRoots.push_back(Root);

			if (ChiOfRoot[Root] != 1)
			{
				++NonDisk;
				TotalDefect += 1 - ChiOfRoot[Root];
			}
		}

		S.RCount = static_cast<int32>(S.RegionRoots.size());
		S.ChiFine = FineVertCount - FineEdgeCount + S.SubfaceCount;
		S.RootOf = std::move(RootOf);

		std::vector<char> UsedNodes(G.NodePos.size(), 0);
		for (const FArrEdge& ArrEdge : G.Edges)
		{
			UsedNodes[ArrEdge.A] = 1;
			UsedNodes[ArrEdge.B] = 1;
		}

		for (const FUEdge& Arc : S.Arcs)
		{
			UsedNodes[Arc.U] = 1;
			UsedNodes[Arc.V] = 1;
		}

		const int32 UsedNodeCount = static_cast<int32>(std::count(UsedNodes.begin(), UsedNodes.end(), 1));
		const int32 Ec = static_cast<int32>(G.Edges.size()) + static_cast<int32>(S.Arcs.size());
		const int32 ChiCoarse = UsedNodeCount - Ec + S.RCount;

		JOULE_LOG(Display, Cuts, "%hs shadow-complex: mesh chi %d g %d B %d C %d | %d subfaces -> %d regions (%d glue, %d fail) | %d arcs on %d/%d loops (%d invisible, %d lip-stretch) | %d degen, %d bad-euler tris",
		          Tag, S.MeshChi, S.MeshGenus, S.MeshB, S.MeshComps, S.SubfaceCount, S.RCount, S.GlueCount, S.LookupFail,
		          static_cast<int32>(S.Arcs.size()), S.VisLoops, S.MeshB, S.InvisibleLoops,
		          static_cast<int32>(S.LipHole.size()), S.DegenTris, S.BadEulerTris);
		JOULE_LOG(Display, Cuts, "%hs AUDIT-1 fine chi %d vs mesh %d -> %hs | AUDIT-2 coarse V %d E %d R %d chi %d | non-disk regions %d (defect %d)",
		          Tag, S.ChiFine, S.MeshChi, S.ChiFine == S.MeshChi ? "OK" : "CONSTRUCTION DEFECT",
		          UsedNodeCount, Ec, S.RCount, ChiCoarse, NonDisk, TotalDefect);

		S.Audit = FComplexAuditCounts{S.ChiFine, S.MeshChi, NonDisk, TotalDefect, S.MeshGenus};

		Ledger.bAuditOk = S.ChiFine == S.MeshChi;

		if (!Ledger.bAuditOk)
		{
			JOULE_LOG(Display, Cuts, "%hs ledger withheld: AUDIT-1 construction defect", Tag);
			EmitLedgerViz(G, S, Ledger, PMin, Scale, Res, LatDepth, Tag, Sink);
			return false;
		}

		return true;
	}

	static int32 RegionIndexOf(const FComplexBuildScratch& S, int32 Root)
	{
		JOULE_CHECK(S.RegIxOfRoot[Root] >= 0);

		return S.RegIxOfRoot[Root];
	}

	bool DualSides(const FSurfaceFaceGraph& G, const FComplexBuildScratch& S, int32 Ei, int32& OutA,
	               int32& OutB)
	{
		if (Ei >= S.SegCount)
		{
			const int32 Ai = Ei - S.SegCount;
			OutA = RegionIndexOf(S, S.ArcRegion[Ai]);
			OutB = S.RCount + S.ArcLoop[Ai];
			return true;
		}

		const FUEdge Pr = MakeUEdge(G.Edges[Ei].A, G.Edges[Ei].B);
		const auto First = std::lower_bound(S.SegFlanks.begin(), S.SegFlanks.end(), FFlankEntry{Pr, std::numeric_limits<int32>::min()});
		if (First == S.SegFlanks.end() || !(First->Seg == Pr))
		{
			return false;
		}

		std::vector<int32> Roots;
		for (auto It = First; It != S.SegFlanks.end() && It->Seg == Pr; ++It)
		{
			Roots.push_back(S.RootOf[It->Subface]);
		}

		std::sort(Roots.begin(), Roots.end());
		Roots.erase(std::unique(Roots.begin(), Roots.end()), Roots.end());

		if (Roots.size() == 2)
		{
			OutA = RegionIndexOf(S, *Roots.begin());
			OutB = RegionIndexOf(S, *std::next(Roots.begin()));
			return true;
		}

		if (Roots.size() == 1)
		{
			const auto Hole = S.LipHole.find(Pr);
			if (Hole != S.LipHole.end())
			{
				OutA = RegionIndexOf(S, *Roots.begin());
				OutB = S.RCount + Hole->second;
				return true;
			}
		}

		return false;
	}

	bool BuildTreeCotreeLedger(const FSurfaceFaceGraph& G, FComplexBuildScratch& S,
	                           FComplexLedger& Ledger, const Vec3& PMin, double Scale,
	                           int32 Res, int32 LatDepth, const char* Tag, FVizSink* Sink)
	{
		S.NodeCount = static_cast<int32>(G.NodePos.size());
		S.SegCount = static_cast<int32>(G.Edges.size());
		S.CEdgeCount = S.SegCount + static_cast<int32>(S.Arcs.size());

		const auto CEdgeEnds = [&G, &Arcs = S.Arcs, SegCount = S.SegCount](int32 Ei) -> FCEdgeEnds
		{
			return Ei < SegCount ? FCEdgeEnds{G.Edges[Ei].A, G.Edges[Ei].B}
			                     : FCEdgeEnds{Arcs[Ei - SegCount].U, Arcs[Ei - SegCount].V};
		};

		S.CEdgeLen.resize(S.CEdgeCount);
		for (int32 Ei = 0; Ei < S.CEdgeCount; ++Ei)
		{
			const FCEdgeEnds E = CEdgeEnds(Ei);
			S.CEdgeLen[Ei] = (G.NodePos[E.A] - G.NodePos[E.B]).norm();
		}

		S.RegIxOfRoot.assign(S.SubfaceCount, -1);
		int32 RegionCount = 0;
		for (const int32 RegionRoot : S.RegionRoots)
		{
			S.RegIxOfRoot[RegionRoot] = RegionCount++;
		}

		S.DualA.assign(S.CEdgeCount, -1);
		S.DualB.assign(S.CEdgeCount, -1);
		S.bDual.assign(S.CEdgeCount, 0);
		ParallelFor(S.CEdgeCount, [&G, &S](int32 Ei)
		{
			S.bDual[Ei] = DualSides(G, S, Ei, S.DualA[Ei], S.DualB[Ei]) ? 1 : 0;
		});

		std::vector<int32> NParent(S.NodeCount);
		for (int32 i = 0; i < S.NodeCount; ++i)
		{
			NParent[i] = i;
		}
		auto FindN = [&NParent](int32 X) { return FindRootOf(NParent, X); };

		std::vector<int32> Rest;

		for (int32 Ei = 0; Ei < S.CEdgeCount; ++Ei)
		{
			const FCEdgeEnds E = CEdgeEnds(Ei);
			const int32 Ra = FindN(E.A);
			const int32 Rb = FindN(E.B);
			if (Ra != Rb)
			{
				NParent[Ra] = Rb;
			}
			else
			{
				Rest.push_back(Ei);
			}
		}

		S.NDual = S.RCount + S.VisLoops;
		std::vector<int32> DualParent(S.NDual);
		for (int32 i = 0; i < S.NDual; ++i)
		{
			DualParent[i] = i;
		}
		auto FindD = [&DualParent](int32 X) { return FindRootOf(DualParent, X); };

		for (int32 Ei : Rest)
		{
			if (S.bDual[Ei])
			{
				const int32 Ra = FindD(S.DualA[Ei]);
				const int32 Rb = FindD(S.DualB[Ei]);
				if (Ra != Rb)
				{
					DualParent[Ra] = Rb;
					S.Cotree.push_back(Ei);
					continue;
				}
			}

			S.Generators.push_back(Ei);
		}

		Ledger.HandleClasses = static_cast<int32>(S.Generators.size());

		JOULE_LOG(Display, Cuts, "%hs ledger: %d handle generators (mesh 2g %hs%d) | seam: %d visible + %d invisible loops",
		          Tag, static_cast<int32>(S.Generators.size()), S.MeshComps == 1 ? "" : "per-comp unknown, total ",
		          2 * S.MeshGenus, S.VisLoops, S.InvisibleLoops);

		if (S.Generators.empty())
		{
			EmitLedgerViz(G, S, Ledger, PMin, Scale, Res, LatDepth, Tag, Sink);
			return false;
		}

		if (S.Generators.size() > GMaxLedgerClasses)
		{
			JOULE_LOG(Display, Cuts, "%hs tighten skipped: ledger wider than 64 classes (%d)", Tag,
			          static_cast<int32>(S.Generators.size()));
			EmitLedgerViz(G, S, Ledger, PMin, Scale, Res, LatDepth, Tag, Sink);
			return false;
		}

		return true;
	}

	FCEdgeEnds TightenCEdgeEnds(const FSurfaceFaceGraph& G, const FComplexBuildScratch& S, int32 Ei)
	{
		return Ei < S.SegCount ? FCEdgeEnds{G.Edges[Ei].A, G.Edges[Ei].B}
		                       : FCEdgeEnds{S.Arcs[Ei - S.SegCount].U, S.Arcs[Ei - S.SegCount].V};
	}

	void BuildTightenTree(const FNodeAdjacency& NodeAdj, const std::vector<double>& CEdgeLen,
	                      const std::vector<uint64>& Ann, int32 NodeCount, int32 Root, FTightenTree& Tree)
	{
		Tree.Dist.assign(NodeCount, std::numeric_limits<double>::infinity());
		Tree.PrevNode.assign(NodeCount, -1);
		Tree.PrevEdge.assign(NodeCount, -1);
		Tree.Pot.assign(NodeCount, 0);

		std::priority_queue<FDistNode, std::vector<FDistNode>, std::greater<FDistNode>> PQ;
		Tree.Dist[Root] = 0.0;
		PQ.push({0.0, Root});

		while (!PQ.empty())
		{
			const double D = PQ.top().Dist;
			const int32 U = PQ.top().Node;
			PQ.pop();

			if (D > Tree.Dist[U])
			{
				continue;
			}

			for (int32 Slot = NodeAdj.Start[U]; Slot < NodeAdj.Start[U + 1]; ++Slot)
			{
				const FNodeStep& Step = NodeAdj.Steps[Slot];
				const double Nd = D + CEdgeLen[Step.Edge];
				if (Nd < Tree.Dist[Step.Node])
				{
					Tree.Dist[Step.Node] = Nd;
					Tree.PrevNode[Step.Node] = U;
					Tree.PrevEdge[Step.Node] = Step.Edge;
					Tree.Pot[Step.Node] = Tree.Pot[U] ^ Ann[Step.Edge];
					PQ.push({Nd, Step.Node});
				}
			}
		}
	}

	std::map<uint64, FTightenClassBest> TightenBestFromSource(const FSurfaceFaceGraph& G, const FComplexBuildScratch& S,
	                                                           const FNodeAdjacency& NodeAdj,
	                                                           const std::vector<uint64>& Ann, int32 Root)
	{
		FTightenTree Tree;
		BuildTightenTree(NodeAdj, S.CEdgeLen, Ann, S.NodeCount, Root, Tree);

		// Best per class in a flat table; the ordered map is built once at the end
		std::unordered_map<uint64, int32> SlotOfClass;
		std::vector<uint64> Classes;
		std::vector<FTightenClassBest> Bests;
		for (int32 Ei = 0; Ei < S.CEdgeCount; ++Ei)
		{
			const FCEdgeEnds E = TightenCEdgeEnds(G, S, Ei);

			if (std::isinf(Tree.Dist[E.A]) || std::isinf(Tree.Dist[E.B]))
			{
				continue;
			}
			if (Tree.PrevEdge[E.A] == Ei || Tree.PrevEdge[E.B] == Ei)
			{
				continue;
			}

			const uint64 Cls = Tree.Pot[E.A] ^ Tree.Pot[E.B] ^ Ann[Ei];
			if (!Cls)
			{
				continue;
			}

			const double L = Tree.Dist[E.A] + Tree.Dist[E.B] + S.CEdgeLen[Ei];
			const auto Slot = SlotOfClass.try_emplace(Cls, static_cast<int32>(Bests.size()));
			if (Slot.second)
			{
				Classes.push_back(Cls);
				Bests.push_back({L, Root, Ei});
			}
			else if (L < Bests[Slot.first->second].Len)
			{
				Bests[Slot.first->second] = {L, Root, Ei};
			}
		}

		// Each class's loop through this tree, while it is at hand
		for (FTightenClassBest& Entry : Bests)
		{
			const FCEdgeEnds E = TightenCEdgeEnds(G, S, Entry.Edge);

			std::vector<int32> Pa;
			std::vector<int32> Pb;
			bool bBroken = false;

			for (int32 X = E.A; X != Root;)
			{
				if (Tree.PrevNode[X] < 0)
				{
					bBroken = true;
					break;
				}
				Pa.push_back(Tree.PrevEdge[X]);
				X = Tree.PrevNode[X];
			}

			for (int32 X = E.B; !bBroken && X != Root;)
			{
				if (Tree.PrevNode[X] < 0)
				{
					bBroken = true;
					break;
				}
				Pb.push_back(Tree.PrevEdge[X]);
				X = Tree.PrevNode[X];
			}

			if (bBroken)
			{
				continue;
			}

			const std::set<int32> PaSet(Pa.begin(), Pa.end());
			bool bShared = false;
			for (int32 Ei : Pb)
			{
				if (PaSet.count(Ei))
				{
					bShared = true;
					break;
				}
			}

			// Non-simple loop? Another class representative will cover it
			if (bShared)
			{
				continue;
			}

			Entry.Loop.assign(Pa.rbegin(), Pa.rend());
			Entry.Loop.push_back(Entry.Edge);
			Entry.Loop.insert(Entry.Loop.end(), Pb.begin(), Pb.end());
		}

		std::map<uint64, FTightenClassBest> Best;
		for (size_t i = 0; i < Classes.size(); ++i)
		{
			Best.emplace(Classes[i], std::move(Bests[i]));
		}

		return Best;
	}

	void TightenGenerators(const FSurfaceFaceGraph& G, FComplexBuildScratch& S,
	                       FComplexLedger& Ledger, const Vec3& PMin, double Scale,
	                       int32 Res, int32 LatDepth, const char* Tag, FVizSink* Sink)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::TightenGenerators);

		const auto CEdgeEnds = [&G, &Arcs = S.Arcs, SegCount = S.SegCount](int32 Ei) -> FCEdgeEnds
		{
			return Ei < SegCount ? FCEdgeEnds{G.Edges[Ei].A, G.Edges[Ei].B}
			                     : FCEdgeEnds{Arcs[Ei - SegCount].U, Arcs[Ei - SegCount].V};
		};

		std::vector<uint64> Ann(S.CEdgeCount, 0);
		for (size_t k = 0; k < S.Generators.size(); ++k)
		{
			Ann[S.Generators[k]] = 1ull << k;
		}

		{
			std::vector<std::vector<int32>> FaceEdges(S.NDual);
			std::vector<std::array<int32, 2>> EdgeFaces(S.CEdgeCount, {-1, -1});
			for (int32 Ei = 0; Ei < S.CEdgeCount; ++Ei)
			{
				if (S.bDual[Ei])
				{
					FaceEdges[S.DualA[Ei]].push_back(Ei);
					FaceEdges[S.DualB[Ei]].push_back(Ei);
					EdgeFaces[Ei] = {S.DualA[Ei], S.DualB[Ei]};
				}
			}

			std::vector<char> Unknown(S.CEdgeCount, 0);
			int32 UnknownCount = 0;
			for (int32 Ei : S.Cotree)
			{
				if (!Unknown[Ei])
				{
					Unknown[Ei] = 1;
					++UnknownCount;
				}
			}

			std::vector<int32> UnkCount(S.NDual, 0);
			for (int32 DualFace = 0; DualFace < S.NDual; ++DualFace)
			{
				for (int32 Ei : FaceEdges[DualFace])
				{
					UnkCount[DualFace] += Unknown[Ei];
				}
			}

			// A face that drops to one unknown is peeled later in the same pass when it comes after the current face
			std::priority_queue<int32, std::vector<int32>, std::greater<int32>> ThisPass;
			std::priority_queue<int32, std::vector<int32>, std::greater<int32>> NextPass;
			for (int32 DualFace = 0; DualFace < S.NDual; ++DualFace)
			{
				if (UnkCount[DualFace] == 1)
				{
					ThisPass.push(DualFace);
				}
			}

			while (UnknownCount > 0 && !ThisPass.empty())
			{
				while (!ThisPass.empty())
				{
					const int32 DualFace = ThisPass.top();
					ThisPass.pop();
					if (UnkCount[DualFace] != 1)
					{
						continue;
					}

					int32 UnkEdge = -1;
					for (int32 Ei : FaceEdges[DualFace])
					{
						if (Unknown[Ei])
						{
							UnkEdge = Ei;
							break;
						}
					}

					uint64 X = 0;
					for (int32 Ei : FaceEdges[DualFace])
					{
						if (Ei != UnkEdge)
						{
							X ^= Ann[Ei];
						}
					}

					Ann[UnkEdge] = X;
					Unknown[UnkEdge] = 0;
					--UnknownCount;

					for (const int32 Other : EdgeFaces[UnkEdge])
					{
						if (--UnkCount[Other] == 1)
						{
							if (Other > DualFace)
							{
								ThisPass.push(Other);
							}
							else
							{
								NextPass.push(Other);
							}
						}
					}
				}

				std::swap(ThisPass, NextPass);
			}
		}

		// Steps per node in c-edge order, as the per-node lists held them
		FNodeAdjacency NodeAdj;
		NodeAdj.Start.assign(S.NodeCount + 1, 0);
		for (int32 Ei = 0; Ei < S.CEdgeCount; ++Ei)
		{
			const FCEdgeEnds E = CEdgeEnds(Ei);
			++NodeAdj.Start[E.A + 1];
			++NodeAdj.Start[E.B + 1];
		}
		for (int32 n = 0; n < S.NodeCount; ++n)
		{
			NodeAdj.Start[n + 1] += NodeAdj.Start[n];
		}

		NodeAdj.Steps.resize(NodeAdj.Start[S.NodeCount]);
		std::vector<int32> Cursor(NodeAdj.Start.begin(), NodeAdj.Start.end() - 1);
		for (int32 Ei = 0; Ei < S.CEdgeCount; ++Ei)
		{
			const FCEdgeEnds E = CEdgeEnds(Ei);
			NodeAdj.Steps[Cursor[E.A]++] = {E.B, Ei};
			NodeAdj.Steps[Cursor[E.B]++] = {E.A, Ei};
		}

		std::vector<int32> LiveNodes;
		for (int32 n = 0; n < S.NodeCount; ++n)
		{
			if (NodeAdj.Start[n + 1] > NodeAdj.Start[n])
			{
				LiveNodes.push_back(n);
			}
		}

		const int32 NSrc = S.CEdgeCount < GTightenEdgeBudget ? GTightenSourcesSmall : GTightenSourcesLarge;
		const size_t Stride = std::max<size_t>(1, LiveNodes.size() / NSrc);

		std::set<int32> Sources;
		for (size_t i = 0; i < LiveNodes.size(); i += Stride)
		{
			Sources.insert(LiveNodes[i]);
		}

		for (int32 Ei : S.Generators)
		{
			Sources.insert(CEdgeEnds(Ei).A);
			Sources.insert(CEdgeEnds(Ei).B);
		}

		// One shortest-path tree per source, independent work
		const std::vector<int32> SourceList(Sources.begin(), Sources.end());
		std::vector<std::map<uint64, FTightenClassBest>> BestBySource(SourceList.size());

		ParallelFor(static_cast<int32>(SourceList.size()), [&G, &S, &NodeAdj, &Ann, &SourceList, &BestBySource](int32 SourceIndex)
		{
			BestBySource[SourceIndex] = TightenBestFromSource(G, S, NodeAdj, Ann, SourceList[SourceIndex]);
		});

		// Merge in source order so ties resolve as the serial sweep did
		std::map<uint64, FTightenClassBest> BestByClass;
		for (const std::map<uint64, FTightenClassBest>& Best : BestBySource)
		{
			for (const auto& [Cls, Cand] : Best)
			{
				const auto Cur = BestByClass.find(Cls);
				if (Cur == BestByClass.end() || Cand.Len < Cur->second.Len)
				{
					BestByClass[Cls] = Cand;
				}
			}
		}

		struct FTightCand
		{
			double Len = 0.0;
			uint64 Cls = 0;
			std::vector<int32> Edges;
		};

		// The winning source already traced each class's loop
		std::vector<FTightCand> Cands;
		for (const auto& [ClassBits, Best] : BestByClass)
		{
			if (Best.Loop.empty())
			{
				continue;
			}

			FTightCand Cand;
			Cand.Len = Best.Len;
			Cand.Cls = ClassBits;
			Cand.Edges = Best.Loop;
			Cands.push_back(std::move(Cand));
		}

		const auto AssembleOk = [&](const std::vector<int32>& Chain) -> bool
		{
			if (Chain.empty())
			{
				return false;
			}
			FCEdgeEnds E0 = CEdgeEnds(Chain[0]);
			if (Chain.size() > 1)
			{
				const FCEdgeEnds E1 = CEdgeEnds(Chain[1]);
				if (E0.B != E1.A && E0.B != E1.B
					&& (E0.A == E1.A || E0.A == E1.B))
				{
					std::swap(E0.A, E0.B);
				}
			}
			bool bOk = Chain[0] < S.SegCount;
			int32 Cur = E0.B;
			for (size_t i = 1; i < Chain.size(); ++i)
			{
				const FCEdgeEnds E = CEdgeEnds(Chain[i]);
				if (E.A == Cur)
				{
					Cur = E.B;
				}
				else if (E.B == Cur)
				{
					Cur = E.A;
				}
				else
				{
					return false;
				}
				if (Chain[i] >= S.SegCount)
				{
					bOk = false;
				}
			}
			return bOk;
		};

		std::sort(Cands.begin(), Cands.end(),
		          [](const FTightCand& A, const FTightCand& B) { return A.Len < B.Len; });

		const auto HighBit = [](uint64 V)
		{
			int32 Hb = -1;
			for (int32 b = 63; b >= 0; --b)
			{
				if ((V >> b) & 1)
				{
					Hb = b;
					break;
				}
			}
			return Hb;
		};

		std::map<int32, uint64> Basis;
		int32 Tightened = 0;
		int32 Cuttable  = 0;
		double ShortestCuttable = -1.0;
		int32 ShortestCuttableEdges = 0;
		std::string Lens;

		for (const FTightCand& Cand : Cands)
		{
			uint64 V = Cand.Cls;
			bool bNew = false;

			while (V)
			{
				const int32 Hb = HighBit(V);
				const auto It = Basis.find(Hb);
				if (It != Basis.end())
				{
					V ^= It->second;
				}
				else
				{
					Basis.emplace(Hb, V);
					bNew = true;
					break;
				}
			}

			if (!bNew)
			{
				continue;
			}

			++Tightened;

			const bool bCuttable = AssembleOk(Cand.Edges);
			FComplexLedger::FGenerator Kept;
			Kept.Len = Cand.Len;
			Kept.bCuttable = bCuttable;

			if (bCuttable)
			{
				Kept.SegEdges = Cand.Edges;
				++Cuttable;

				if (ShortestCuttable < 0.0 || Cand.Len < ShortestCuttable)
				{
					ShortestCuttable = Cand.Len;
					ShortestCuttableEdges = static_cast<int32>(Cand.Edges.size());
				}
			}

			Ledger.Tightened.push_back(std::move(Kept));

			if (Tightened <= GTightenLogLimit)
			{
				char Buf[48];
				std::snprintf(Buf, sizeof(Buf), "%s%.1f%s", Lens.empty() ? "" : " ", Cand.Len,
				              bCuttable ? "" : "!");
				Lens += Buf;
			}

			if (Tightened == static_cast<int32>(S.Generators.size()))
			{
				break;
			}
		}
		
		int32 RawFallback = 0;
		for (size_t k = 0; k < S.Generators.size(); ++k)
		{
			uint64 V = 1ull << k;

			for (auto It = Basis.rbegin(); It != Basis.rend(); ++It)
			{
				if ((V >> It->first) & 1)
				{
					V ^= It->second;
				}
			}

			if (V)
			{
				Basis.emplace(HighBit(V), V);
				++RawFallback;
			}
		}
		
		JOULE_LOG(Display, Cuts, "%hs tighten: %d/%d classes (%d cuttable, %d raw-fallback) | shortest cuttable %.1f (%d edges) | lens: %hs",
		          Tag, Tightened, static_cast<int32>(S.Generators.size()), Cuttable, RawFallback,
		          ShortestCuttable, ShortestCuttableEdges, Lens.empty() ? "-" : Lens.c_str());
		
		EmitLedgerViz(G, S, Ledger, PMin, Scale, Res, LatDepth, Tag, Sink);
	}

	FComplexLedger FComplexLedger::Build(const FBuildContext& Ctx, const FMesh& Mesh,
	                                  const FSurfaceFaceGraph& G,
	                                  const FComplexShadowData& Shadow, const Vec3& PMin,
	                                  double Scale, int32 Res, int32 LatDepth, const char* Tag, FVizSink* Sink)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::FComplexLedger::Build);
	
		FComplexLedger Ledger;
	
		if (G.Edges.empty() || Mesh.NumFaces() == 0)
		{
			return Ledger;
		}
	
		const int32 NV = Mesh.NumVerts();
		const int32 NF = Mesh.NumFaces();
		const double FineToVox = static_cast<double>(1 << LatDepth) / Res;
	
		std::vector<Vec3> Q(NV);
		for (int32 Vert = 0; Vert < NV; ++Vert)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				Q[Vert](k) = (Mesh.VRest(Vert, k) - PMin(k)) * Scale * FineToVox;
			}
		}

		FComplexBuildScratch S;
		BuildMeshReference(Mesh, NV, NF, S);
		BuildNodeRegistry(Mesh, G, Shadow, Q, S);
		TracePlanarSubfaces(Mesh, G, Shadow, Q, NF, S);
		GlueRegions(S);
		WalkBoundaryArcs(Shadow, S);

		if (!AuditComplex(G, S, Ledger, PMin, Scale, Res, LatDepth, Tag, Sink))
		{
			return Ledger;
		}
	
		if (!BuildTreeCotreeLedger(G, S, Ledger, PMin, Scale, Res, LatDepth, Tag, Sink))
		{
			return Ledger;
		}
	
		TightenGenerators(G, S, Ledger, PMin, Scale, Res, LatDepth, Tag, Sink);

		return Ledger;
	}
}
