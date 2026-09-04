// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Cuts/Topology.h"
#include "JOULECore/Internal/JOULE/Topology/ComplexLedger.h"
#include "JOULECore/Internal/JOULE/Topology/Dijkstra.h"
#include "JOULECore/Internal/JOULE/Topology/PlaneSplit.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace JOULE
{
	inline constexpr int32 GArcBridgeMaxEdges = 32;

	struct FArcStep
	{
		int32 From = -1;
		int32 To   = -1;
	};

	struct FRealizeMiss
	{
		FUEdge Edge{-1, -1};

		/** Plane the shared membership was on */
		int32 Axis  = -1;
		int32 Plane = 0;

		/** Rejected by the straddle test (both triangles one side); otherwise the bin key missed */
		bool bStraddleFail = false;

		/** Fine cell the edge midpoint binned into (bin misses only) */
		int32 Cell[3] = {0, 0, 0};
	};

	struct FEmbedSegment
	{
		int32 NodeA = -1;
		int32 NodeB = -1;

		/** Source mesh triangle the segment crosses */
		int32 Tri = -1;

		/** The voxel face the segment lies on: the authoritative unit of both cut and decoupling */
		FCutFace Face;
	};

	inline bool PruneArcToRegular(std::set<FUEdge>& Arc)
	{
		std::map<int32, std::set<int32>> Nbr;
		for (const FUEdge& E : Arc)
		{
			Nbr[E.U].insert(E.V);
			Nbr[E.V].insert(E.U);
		}

		auto Drop = [&](int32 A, int32 B)
		{
			Arc.erase(MakeUEdge(A, B));
			Nbr[A].erase(B);
			Nbr[B].erase(A);
		};

		bool bChanged = true;
		while (bChanged)
		{
			bChanged = false;

			std::vector<int32> Verts;
			Verts.reserve(Nbr.size());
			for (const auto& [Vert, Neighbors] : Nbr)
			{
				Verts.push_back(Vert);
			}

			for (int32 V : Verts)
			{
				if (Nbr[V].size() == 1)
				{
					Drop(V, *Nbr[V].begin());
					bChanged = true;
				}
			}

			for (int32 V : Verts)
			{
				while (Nbr[V].size() > 2)
				{
					Drop(V, *Nbr[V].begin());
					bChanged = true;
				}
			}
		}

		if (Arc.empty())
		{
			return false;
		}

		for (const auto& [Vert, Neighbors] : Nbr)
		{
			if (Neighbors.size() != 0 && Neighbors.size() != 2)
			{
				return false;
			}
		}

		return true;
	}

	inline std::vector<FCutFace> FacesOfPath(const std::vector<FEmbedSegment>& Segments)
	{
		FCutSet Set;
		for (const FEmbedSegment& Seg : Segments)
		{
			Set.Add(Seg.Face);
		}

		return Set.All();
	}

	inline std::set<FUEdge> ExtractSeamLegPath(const std::set<FUEdge>& Arc, const std::map<int32, int32>& BoundaryCompOf, bool bOpener)
	{
		std::map<int32, std::vector<int32>> Nbr;
		for (const FUEdge& E : Arc)
		{
			Nbr[E.U].push_back(E.V);
			Nbr[E.V].push_back(E.U);
		}
		
		for (auto& [Vert, Neighbors] : Nbr)
		{
			std::sort(Neighbors.begin(), Neighbors.end());
		}

		auto PathEdges = [](const std::map<int32, int32>& Parent, int32 Tail)
		{
			std::set<FUEdge> Path;
			for (int32 V = Tail; Parent.at(V) != V; V = Parent.at(V))
			{
				Path.insert(MakeUEdge(V, Parent.at(V)));
			}
			return Path;
		};

		if (bOpener)
		{
			if (Nbr.empty())
			{
				return {};
			}

			// Two-sweep diameter: farthest vert from an arbitrary start, then farthest from there.
			auto Farthest = [&Nbr](int32 Start, std::map<int32, int32>& Parent) -> int32
			{
				Parent = {{Start, Start}};
				std::vector<int32> Frontier{Start};
				int32 Last = Start;
				while (!Frontier.empty())
				{
					std::vector<int32> Next;
					for (int32 V : Frontier)
					{
						for (int32 W : Nbr.at(V))
						{
							if (Parent.emplace(W, V).second)
							{
								Next.push_back(W);
							}
						}
					}
					if (!Next.empty())
					{
						Last = Next.front();
					}
					Frontier = std::move(Next);
				}
				return Last;
			};

			std::map<int32, int32> Parent;
			const int32 EndA = Farthest(Nbr.begin()->first, Parent);
			const int32 EndB = Farthest(EndA, Parent);
			return EndB == EndA ? std::set<FUEdge>{} : PathEdges(Parent, EndB);
		}

		std::set<int32> Labels;
		for (const auto& [Vert, Neighbors] : Nbr)
		{
			const auto Found = BoundaryCompOf.find(Vert);
			if (Found != BoundaryCompOf.end())
			{
				Labels.insert(Found->second);
			}
		}

		for (const int32 StartLabel : Labels)
		{
			std::map<int32, int32> Parent;
			std::vector<int32> Frontier;
			for (const auto& [Vert, Neighbors] : Nbr)
			{
				const auto Found = BoundaryCompOf.find(Vert);
				if (Found != BoundaryCompOf.end() && Found->second == StartLabel)
				{
					Parent.emplace(Vert, Vert);
					Frontier.push_back(Vert);
				}
			}

			while (!Frontier.empty())
			{
				std::vector<int32> Next;
				for (int32 V : Frontier)
				{
					for (int32 W : Nbr.at(V))
					{
						if (!Parent.emplace(W, V).second)
						{
							continue;
						}

						const auto Found = BoundaryCompOf.find(W);
						if (Found == BoundaryCompOf.end())
						{
							Next.push_back(W);
						}
						else if (Found->second != StartLabel)
						{
							return PathEdges(Parent, W);
						}
					}
				}
				Frontier = std::move(Next);
			}
		}

		return {};
	}

	inline std::set<FUEdge> BridgeArcToLoopOnMesh(const FMesh& Mesh, const std::set<FUEdge>& Arc)
	{
		std::map<int32, std::vector<int32>> Nbr;
		for (const FUEdge& Edge : Arc)
		{
			Nbr[Edge.U].push_back(Edge.V);
			Nbr[Edge.V].push_back(Edge.U);
		}
		
		for (auto& [Vert, Neighbors] : Nbr)
		{
			std::sort(Neighbors.begin(), Neighbors.end());
		}

		auto Farthest = [&Nbr](int32 Start, std::map<int32, int32>& Parent) -> int32
		{
			Parent = {{Start, Start}};
			std::vector<int32> Frontier{Start};
			int32 Last = Start;
			while (!Frontier.empty())
			{
				std::vector<int32> Next;
				for (int32 V : Frontier)
				{
					for (int32 W : Nbr.at(V))
					{
						if (Parent.emplace(W, V).second)
						{
							Next.push_back(W);
						}
					}
				}
				if (!Next.empty())
				{
					Last = Next.front();
				}
				Frontier = std::move(Next);
			}
			return Last;
		};

		if (Nbr.empty())
		{
			return {};
		}

		std::map<int32, int32> Parent;
		const int32 EndA = Farthest(Nbr.begin()->first, Parent);
		const int32 EndB = Farthest(EndA, Parent);
		if (EndB == EndA)
		{
			return {};
		}

		std::set<FUEdge> Chain;
		std::set<int32> ChainVerts{EndB};
		for (int32 V = EndB; Parent.at(V) != V; V = Parent.at(V))
		{
			Chain.insert(MakeUEdge(V, Parent.at(V)));
			ChainVerts.insert(Parent.at(V));
		}

		// Bridge may touch dropped spur verts but never the chain's interior (junctions) or its own
		// edges (riding the chain back).
		std::set<int32> Blocked = ChainVerts;
		Blocked.erase(EndA);
		Blocked.erase(EndB);

		const std::vector<int32> Bridge = DijkstraPath(Mesh, {EndA}, {EndB}, Chain,
		                                               nullptr, nullptr, Blocked.empty() ? nullptr : &Blocked);
		if (Bridge.empty() || static_cast<int32>(Bridge.size()) - 1 > GArcBridgeMaxEdges)
		{
			return {};
		}

		for (size_t i = 0; i + 1 < Bridge.size(); ++i)
		{
			Chain.insert(MakeUEdge(Bridge[i], Bridge[i + 1]));
		}

		return Chain;
	}

	inline std::set<FUEdge> RealizeCutFaces(FMesh& Mesh, const std::vector<FCutFace>& Faces,
	                                        const Vec3& PMin, double Scale, int32 Res, int32 LatDepth,
	                                        std::vector<FRealizeMiss>* OutMisses = nullptr)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(RealizeCutFaces);

		std::set<FUEdge> Out;
		if (Faces.empty() || Mesh.NumFaces() == 0)
		{
			return Out;
		}

		const int32 CellsPerAxis = 1 << LatDepth;
		const double WorldExtent = Res / Scale;
		const double FineWidth = WorldExtent / CellsPerAxis;
		const double SnapEps = GConformSnapFrac * FineWidth;
		const double Extent = (Mesh.VRest.colwise().maxCoeff() - Mesh.VRest.colwise().minCoeff()).maxCoeff();

		// Authoritative keys at the FINE depth (a coarser face expands to the fine faces it covers).
		std::set<uint64> FineKeys;
		for (const FCutFace& Face : Faces)
		{
			const int32 Width = 1 << (LatDepth - Face.Depth);
			const int32 Other0 = (Face.Axis + 1) % 3;
			const int32 Other1 = (Face.Axis + 2) % 3;

			int32 Cell[3] = {};
			Cell[Face.Axis] = Face.I[Face.Axis] * Width;
			for (int32 i = 0; i < Width; ++i)
			{
				for (int32 j = 0; j < Width; ++j)
				{
					Cell[Other0] = Face.I[Other0] * Width + i;
					Cell[Other1] = Face.I[Other1] * Width + j;
					FineKeys.insert(FCutSet::Key(LatDepth, Face.Axis, Cell));
				}
			}
		}

		std::map<FAxisPlane, std::set<int32>> PlaneVerts;
		std::set<int32> ConformVerts;
		
		const double HandoverEps = GHandoverEpsFrac * FineWidth;
		std::set<std::array<int32, 8>> Done;
		
		for (const FCutFace& Face : Faces)
		{
			const int32 Width = 1 << (LatDepth - Face.Depth);
			const int32 Axis = Face.Axis;
			const int32 Plane = Face.I[Axis] * Width;

			if (Plane <= 0 || Plane >= CellsPerAxis)
			{
				// Outer lattice plane: no internal face.
				continue;
			}

			int32 Lo[3];
			int32 Hi[3];
			for (int32 k = 0; k < 3; ++k)
			{
				Lo[k] = Face.I[k] * Width;
				Hi[k] = Lo[k] + Width;
			}

			const int32 Other0 = (Axis + 1) % 3;
			const int32 Other1 = (Axis + 2) % 3;
			for (const int32 Transverse : {Other0, Other1})
			{
				Lo[Transverse] = std::max(0, Lo[Transverse] - Width);
				Hi[Transverse] = std::min(CellsPerAxis, Hi[Transverse] + Width);
			}

			const std::array<int32, 8> Key{Axis, Plane, Lo[0], Lo[1], Lo[2], Hi[0], Hi[1], Hi[2]};
			if (!Done.insert(Key).second)
			{
				continue;
			}

			Vec3 BoxLo;
			Vec3 BoxHi;
			for (int32 k = 0; k < 3; ++k)
			{
				BoxLo(k) = PMin(k) + Lo[k] * FineWidth;
				BoxHi(k) = PMin(k) + Hi[k] * FineWidth;
			}

			std::set<int32>& OnPlane = PlaneVerts[{Axis, Plane}];
			SplitTrianglesAlongPlanePatch(
				Mesh, Axis, PMin(Axis) + Plane * FineWidth, BoxLo, BoxHi,
				GPatchBoxEpsFrac * Extent, SnapEps, &OnPlane, &ConformVerts, HandoverEps);
			
			ConformVerts.insert(OnPlane.begin(), OnPlane.end());
		}

		for (auto& [AxisPlane, OnPlane] : PlaneVerts)
		{
			const double PlaneWorld = PMin(AxisPlane.Axis) + static_cast<double>(AxisPlane.Plane) * FineWidth;

			for (int32 Vert = 0; Vert < static_cast<int32>(Mesh.VRest.rows()); ++Vert)
			{
				if (std::abs(Mesh.VRest(Vert, AxisPlane.Axis) - PlaneWorld) < HandoverEps)
				{
					OnPlane.insert(Vert);
				}
			}
		}

		Mesh.ComputeFeatures();

		std::map<int32, std::vector<FAxisPlane>> VertPlanes;
		for (const auto& [AxisPlane, OnPlane] : PlaneVerts)
		{
			for (int32 Vert : OnPlane)
			{
				VertPlanes[Vert].push_back(AxisPlane);
			}
		}

		MatX Qf(Mesh.NumVerts(), 3);
		const double FineToVox = static_cast<double>(CellsPerAxis) / Res;
		for (int32 Vert = 0; Vert < Mesh.NumVerts(); ++Vert)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				Qf(Vert, k) = (Mesh.VRest(Vert, k) - PMin(k)) * Scale * FineToVox;
			}
		}

		for (const auto& [DirEdge, TriIdx] : Mesh.Edge2Tri)
		{
			const int32 A = DirEdge.U;
			const int32 B = DirEdge.V;

			if (A >= B)
			{
				// each undirected edge once
				continue;
			}

			const auto Opposite = Mesh.Edge2Tri.find({B, A});
			if (Opposite == Mesh.Edge2Tri.end())
			{
				// a boundary edge cannot be a surface crossing
				continue;
			}

			const int32 F0 = TriIdx;
			const int32 F1 = Opposite->second;

			const auto PlanesA = VertPlanes.find(A);
			const auto PlanesB = VertPlanes.find(B);
			if (PlanesA == VertPlanes.end() || PlanesB == VertPlanes.end())
			{
				continue;
			}

			bool bCollected = false;
			std::vector<FRealizeMiss> EdgeMisses;
			for (const FAxisPlane& AxisPlane : PlanesA->second)
			{
				if (std::find(PlanesB->second.begin(), PlanesB->second.end(), AxisPlane) == PlanesB->second.end())
				{
					continue;
				}

				const int32 Axis = AxisPlane.Axis;
				const int32 K = AxisPlane.Plane;
				const double PlaneWorld = PMin(Axis) + static_cast<double>(K) * FineWidth;

				auto CentroidAxis = [&Mesh, Axis](int32 Tri) -> double
				{
					return (Mesh.VRest(Mesh.F(Tri, 0), Axis) + Mesh.VRest(Mesh.F(Tri, 1), Axis)
					        + Mesh.VRest(Mesh.F(Tri, 2), Axis)) / 3.0;
				};

				const int32 Side0 = (CentroidAxis(F0) - PlaneWorld) >= 0.0 ? 1 : -1;
				const int32 Side1 = (CentroidAxis(F1) - PlaneWorld) >= 0.0 ? 1 : -1;

				if (Side0 == Side1)
				{
					if (OutMisses)
					{
						EdgeMisses.push_back({MakeUEdge(A, B), Axis, K, /*bStraddleFail*/ true, {0, 0, 0}});
					}
					continue;
				}

				int32 Cell[3];
				int32 Near[3];
				for (int32 k = 0; k < 3; ++k)
				{
					const double Mid = 0.5 * (Qf(A, k) + Qf(B, k));
					Cell[k] = static_cast<int32>(std::floor(Mid));
					Near[k] = (Mid - Cell[k]) >= 0.5 ? Cell[k] + 1 : Cell[k] - 1;
				}
				Cell[Axis] = K;

				const int32 Other0 = (Axis + 1) % 3;
				const int32 Other1 = (Axis + 2) % 3;
				int32 Try[3] = {Cell[0], Cell[1], Cell[2]};
				for (const int32 C0 : {Cell[Other0], Near[Other0]})
				{
					for (const int32 C1 : {Cell[Other1], Near[Other1]})
					{
						Try[Other0] = C0;
						Try[Other1] = C1;
						if (FineKeys.count(FCutSet::Key(LatDepth, Axis, Try)))
						{
							Out.insert(MakeUEdge(A, B));
							bCollected = true;
							break;
						}
					}
					if (bCollected)
					{
						break;
					}
				}
				if (bCollected)
				{
					break;
				}

				if (OutMisses)
				{
					EdgeMisses.push_back({MakeUEdge(A, B), Axis, K, /*bStraddleFail*/ false,
					                      {Cell[0], Cell[1], Cell[2]}});
				}
			}

			if (OutMisses && !bCollected && !EdgeMisses.empty())
			{
				OutMisses->insert(OutMisses->end(), EdgeMisses.begin(), EdgeMisses.end());
			}
		}

		return Out;
	}

	inline std::vector<FEmbedSegment> SegmentsOfPath(const FSurfaceFaceGraph& Arr, const std::vector<int32>& EdgePath)
	{
		std::vector<FEmbedSegment> Segments;
		Segments.reserve(EdgePath.size());
		for (int32 EdgeIdx : EdgePath)
		{
			const FArrEdge& ArrEdge = Arr.Edges[EdgeIdx];
			Segments.push_back({ArrEdge.A, ArrEdge.B, ArrEdge.Tri, ArrEdge.Face});
		}

		return Segments;
	}

	inline bool EdgeOnRecordedCutFace(const FMesh& Mesh, const FCutSet& Cuts, const FUEdge& Edge,
	                                  const Vec3& PMin, double Scale, int32 Res)
	{
		const Vec3 A = Mesh.VRest.row(Edge.U).transpose();
		const Vec3 B = Mesh.VRest.row(Edge.V).transpose();
		const Vec3 Mid = 0.5 * (A + B);
		const double RootW = Res / Scale;

		for (const FCutFace& Face : Cuts.All())
		{
			const double W = RootW / static_cast<double>(1 << Face.Depth);
			const int32 Axis = Face.Axis;
			const double Plane = PMin(Axis) + Face.I[Axis] * W;
			const double Eps = GHandoverEpsFrac * W;

			if (std::abs(A(Axis) - Plane) > Eps || std::abs(B(Axis) - Plane) > Eps)
			{
				continue;
			}

			bool bInside = true;
			for (const int32 Other : {(Axis + 1) % 3, (Axis + 2) % 3})
			{
				const double Lo = PMin(Other) + Face.I[Other] * W;
				if (Mid(Other) < Lo - Eps || Mid(Other) > Lo + W + Eps)
				{
					bInside = false;
					break;
				}
			}

			if (bInside)
			{
				return true;
			}
		}

		return false;
	}
}
