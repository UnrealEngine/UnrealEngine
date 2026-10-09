// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/ClosestPoint.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Cuts/Topology.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/CoarseSeamGraph.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/ComponentMatch.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/CutRetriangulate.h"
#include "JOULECore/Internal/JOULE/Transfer/BackProject/SectorSplit.h"
#include "JOULECore/Internal/JOULE/Transfer/TriBVH.h"
#include "JOULECore/Internal/JOULE/Voxel/FieldEvaluate.h"
#include "JOULECore/Internal/JOULE/Voxel/LeafQuadrature.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <unordered_map>
#include <vector>

namespace JOULE
{
	inline constexpr int32 GSeamUvRestrictHops = 3;
	inline constexpr double GSeamUvRestrictSlack = 2.0;
	inline constexpr double GSeamUvHostableArea = 1e-12;
	inline constexpr double GSeamUvGoodAgreement = 0.5;
	inline constexpr double GSeamUvWeakAgreementPenalty = 10.0;
	inline constexpr double GSeamUvCascadeFrac = 0.5;
	inline constexpr int32 GSeamUvIncidentVoteWeight = 8;
	inline constexpr double GFieldTransferMaxDisplacement = 0.5;
	inline constexpr int32 GFieldTransferFaceSlots = 24;
	inline constexpr double GFieldTransferSheetBoxSlack = 0.5;

	enum class EFieldTransferGuard : uint8
	{
		Untouched,
		Displaced,
		NoPiece,
		NoLeaf,
		Undetermined,
		Sheet,
		Magnitude,
		Untangled
	};

	struct FFieldTransferSource
	{
		static bool HoldsSlot(const std::array<int32, GFieldTransferFaceSlots>& Slots, int32 Slot)
		{
			return Slot != INDEX_NONE && std::find(Slots.begin(), Slots.end(), Slot) != Slots.end();
		}

		bool SharesSheet(int32 Piece, int32 Leaf, int32 Face, const Vec3& HostA, const Vec3& HostB, const Vec3& HostC) const
		{
			const MatXi& LeafCorner = Pieces[Piece].Cache->Coupling.LeafCorner;
			const std::array<int32, GFieldTransferFaceSlots>& Slots = FaceSlots[Face];
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				if (HoldsSlot(Slots, LeafCorner(Leaf, Corner)))
				{
					return true;
				}
			}

			// The host face passes through the leaf: its field rows came from this face
			const MatX& LeafBox = Pieces[Piece].Cache->Coupling.LeafBox;
			const Vec3 Lo = LeafBox.row(Leaf).head<3>().transpose();
			const Vec3 Hi = LeafBox.row(Leaf).tail<3>().transpose();
			const Vec3 Slack = (Hi - Lo) * GFieldTransferSheetBoxSlack;
			std::vector<Vec3> Clipped;
			if (ClipTriangleToBox(HostA, HostB, HostC, Lo - Slack, Hi + Slack, Clipped) > 0.0)
			{
				return true;
			}

			// A leaf one slot away from one the face's vertices read
			const std::vector<std::vector<int32>>& Leaves = SlotLeaves[Piece];
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				const int32 Slot = LeafCorner(Leaf, Corner);
				if (Slot == INDEX_NONE || Slot >= static_cast<int32>(Leaves.size()))
				{
					continue;
				}
				for (int32 Other : Leaves[Slot])
				{
					for (int32 OtherCorner = 0; OtherCorner < 8; ++OtherCorner)
					{
						if (HoldsSlot(Slots, LeafCorner(Other, OtherCorner)))
						{
							return true;
						}
					}
				}
			}

			return false;
		}

		/** Chart pieces with a solved field, placed into the coarse atlas */
		std::vector<FCarriedPiece> Pieces;

		/** Per piece, per corner slot: the leaves reading it */
		std::vector<std::vector<std::vector<int32>>> SlotLeaves;

		/** Per coarse face: the piece holding its three vertices */
		std::vector<int32> PieceOfFace;

		/** Per coarse face: the corner slots its three vertices read */
		std::vector<std::array<int32, GFieldTransferFaceSlots>> FaceSlots;

		/** Per coarse face: its longest uv edge */
		std::vector<double> FaceUvSize;
	};

	struct FCoarseSource
	{
		Vec3 Corner(int32 Face, int32 K) const
		{
			return Rest->row((*F)(Face, K)).transpose();
		}

		Vec2 UvAt(int32 Face, const Vec3& Bary) const
		{
			return Bary(0) * Uv->row((*F)(Face, 0)).transpose() + Bary(1) * Uv->row((*F)(Face, 1)).transpose()
			     + Bary(2) * Uv->row((*F)(Face, 2)).transpose();
		}

		double Project(const Vec3& P, int32 Face, Vec2& OutUv) const
		{
			Vec3 Foot;
			Vec3 Bary;
			ClosestOnTriangle(P, Corner(Face, 0), Corner(Face, 1), Corner(Face, 2), Foot, Bary);
			OutUv = UvAt(Face, Bary);

			return (P - Foot).norm();
		}

		/** Rest positions */
		const MatX* Rest = nullptr;

		/** Faces */
		const MatXi* F = nullptr;

		/** Solved UVs */
		const MatX* Uv = nullptr;
	};

	struct FSeamUvAssigner
	{
		FSeamUvAssigner(const FSeamCutMesh& InCut, const FSectorCopies& InCopies, const FCoarseSeamGraph& InSeams,
		                const FCoarseSource& InCoarse, const std::vector<double>& InTriSense,
		                const std::unordered_map<int32, int32>& InPositionOfPathVertex)
			: Cut(InCut)
			, Copies(InCopies)
			, Seams(InSeams)
			, Coarse(InCoarse)
			, TriSense(InTriSense)
			, PositionOfPathVertex(InPositionOfPathVertex)
		{
		}

		bool GlobalClosest(int32 Vert, int32& OutFace, Vec3& OutBary, double& OutDistSq) const
		{
			if (Components != nullptr && Components->Fine.Num > 1)
			{
				const int32 Original = Cut.Sources[Vert].Vertices[0];
				const int32 K = Original >= 0 ? Components->Fine.OfVert[Original] : -1;
				if (K >= 0 && Components->NumCoarseFacesOf[K] > 0)
				{
					const FComponentMatch* Match = Components;
					return CoarseBvh->ClosestWhere(Cut.Pos[Vert], [Match, K](int32 Face) { return Match->CoarseFaceServes(Face, K); }, OutFace, OutBary, OutDistSq);
				}
			}

			return CoarseBvh->Closest(Cut.Pos[Vert], OutFace, OutBary, OutDistSq);
		}

		int32 SideFace(int32 Segment, int32 Side) const
		{
			if (Segment < 0)
			{
				return -1;
			}
			const FSeamSegment& S = Seams.Segments[Segment];

			return Side == 0 ? S.FaceLeft : S.FaceRight;
		}

		void BuildAdjacency()
		{
			const int32 NumVerts = static_cast<int32>(Cut.Pos.size());
			const int32 NumFaces = static_cast<int32>(Cut.Faces.size());

			std::vector<int32> Degree(NumVerts, 0);
			for (const std::array<int32, 3>& F : Cut.Faces)
			{
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					Degree[F[Corner]] += 2;
				}
			}

			NeighborStart.assign(NumVerts + 1, 0);
			VertFaceStart.assign(NumVerts + 1, 0);
			for (int32 Vert = 0; Vert < NumVerts; ++Vert)
			{
				NeighborStart[Vert + 1] = NeighborStart[Vert] + Degree[Vert];
				VertFaceStart[Vert + 1] = VertFaceStart[Vert] + Degree[Vert] / 2;
			}

			NeighborData.assign(NeighborStart[NumVerts], -1);
			VertFaceData.assign(VertFaceStart[NumVerts], -1);
			std::vector<int32> Fill(NumVerts, 0);
			std::vector<int32> FaceFill(NumVerts, 0);
			for (int32 Face = 0; Face < NumFaces; ++Face)
			{
				const std::array<int32, 3>& F = Cut.Faces[Face];
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const int32 V = F[Corner];
					NeighborData[NeighborStart[V] + Fill[V]++] = F[(Corner + 1) % 3];
					NeighborData[NeighborStart[V] + Fill[V]++] = F[(Corner + 2) % 3];
					VertFaceData[VertFaceStart[V] + FaceFill[V]++] = Face;
				}
			}

			for (int32 Vert = 0; Vert < NumVerts; ++Vert)
			{
				int32* Begin = NeighborData.data() + NeighborStart[Vert];
				int32* End = NeighborData.data() + NeighborStart[Vert + 1];
				std::sort(Begin, End);
				int32* Unique = std::unique(Begin, End);
				std::fill(Unique, End, -1);
			}

			VertexNormal.assign(NumVerts, Vec3::Zero());
			for (int32 Face = 0; Face < NumFaces; ++Face)
			{
				const std::array<int32, 3>& F = Cut.Faces[Face];
				const Vec3 Normal = (Cut.Pos[F[1]] - Cut.Pos[F[0]]).cross(Cut.Pos[F[2]] - Cut.Pos[F[0]]) * TriSense[Cut.FaceOrigin[Face]];
				VertexNormal[F[0]] += Normal;
				VertexNormal[F[1]] += Normal;
				VertexNormal[F[2]] += Normal;
			}

			const int32 NumCoarseFaces = static_cast<int32>(Coarse.F->rows());
			CoarseFaceNormal.resize(NumCoarseFaces);
			CoarseFaceSize.resize(NumCoarseFaces);
			bCoarseFaceHostable.assign(NumCoarseFaces, 1);
			for (int32 Face = 0; Face < NumCoarseFaces; ++Face)
			{
				CoarseFaceNormal[Face] = (Coarse.Corner(Face, 1) - Coarse.Corner(Face, 0)).cross(Coarse.Corner(Face, 2) - Coarse.Corner(Face, 0));
				CoarseFaceSize[Face] = std::max({(Coarse.Corner(Face, 1) - Coarse.Corner(Face, 0)).norm(),
				                                 (Coarse.Corner(Face, 2) - Coarse.Corner(Face, 1)).norm(),
				                                 (Coarse.Corner(Face, 0) - Coarse.Corner(Face, 2)).norm()});
				const Vec2 U0 = Coarse.Uv->row((*Coarse.F)(Face, 0)).transpose();
				const Vec2 E1 = Coarse.Uv->row((*Coarse.F)(Face, 1)).transpose() - U0;
				const Vec2 E2 = Coarse.Uv->row((*Coarse.F)(Face, 2)).transpose() - U0;
				bCoarseFaceHostable[Face] = std::abs(E1(0) * E2(1) - E1(1) * E2(0)) > GSeamUvHostableArea ? 1 : 0;
			}

			std::map<FUEdge, std::vector<int32>> FacesOnEdge;
			for (int32 Face = 0; Face < NumCoarseFaces; ++Face)
			{
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					FacesOnEdge[MakeUEdge((*Coarse.F)(Face, Corner), (*Coarse.F)(Face, (Corner + 1) % 3))].push_back(Face);
				}
			}

			CoarseAcross.assign(NumCoarseFaces, {-1, -1, -1});
			for (int32 Face = 0; Face < NumCoarseFaces; ++Face)
			{
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const std::vector<int32>& List = FacesOnEdge[MakeUEdge((*Coarse.F)(Face, Corner), (*Coarse.F)(Face, (Corner + 1) % 3))];
					if (List.size() == 2)
					{
						CoarseAcross[Face][Corner] = List[0] == Face ? List[1] : List[0];
					}
				}
			}
		}

		void Dilate(int32 Seed, int32 Hops, std::vector<int32>& OutFaces) const
		{
			OutFaces.push_back(Seed);
			int32 Begin = static_cast<int32>(OutFaces.size()) - 1;
			for (int32 Hop = 0; Hop < Hops; ++Hop)
			{
				const int32 End = static_cast<int32>(OutFaces.size());
				for (int32 i = Begin; i < End; ++i)
				{
					for (int32 Across : CoarseAcross[OutFaces[i]])
					{
						if (Across >= 0 && std::find(OutFaces.begin(), OutFaces.end(), Across) == OutFaces.end())
						{
							OutFaces.push_back(Across);
						}
					}
				}
				Begin = End;
			}
		}

		void AssignDuplicates()
		{
			for (int32 Vert = 0; Vert < static_cast<int32>(Cut.Pos.size()); ++Vert)
			{
				const FDupInfo& Dup = Cut.DupOf[Vert];
				if (Dup.Point < 0 || Dup.Side < 0)
				{
					continue;
				}

				const int32 Face = SideFace(Cut.EdgePoints[Dup.Point].Segment, Dup.Side);
				if (Face < 0)
				{
					continue;
				}

				Coarse.Project(Cut.Pos[Vert], Face, Uv[Vert]);
				Host[Vert] = Face;
				bResolved[Vert] = 1;
			}
		}

		int32 RealEdgeSide(int32 V, int32 U, int32 Face, const FPathRealEdge& Edge) const
		{
			const Vec3& From = Cut.Pos[Edge.From];
			const Vec3 D = Cut.Pos[Edge.To] - From;
			const std::array<int32, 3>& F = Cut.Faces[Face];
			const Vec3 Normal = (Cut.Pos[F[1]] - Cut.Pos[F[0]]).cross(Cut.Pos[F[2]] - Cut.Pos[F[0]]) * TriSense[Cut.FaceOrigin[Face]];
			int32 R = F[0];
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				if (F[Corner] != V && F[Corner] != U)
				{
					R = F[Corner];
				}
			}

			return D.cross(Normal).dot(Cut.Pos[R] - From) > 0.0 ? 1 : 0;
		}

		void AssignSeamCopies()
		{
			std::vector<int32> Evidence;

			// Per piece of evidence: (segment, side, face)
			std::vector<std::array<int32, 3>> Detailed;
			for (const std::pair<const int32, std::vector<int32>>& Entry : Copies.CopiesOf)
			{
				const int32 PathVert = Entry.first;
				const auto FoundPos = PositionOfPathVertex.find(PathVert);
				const int32 Pos = FoundPos == PositionOfPathVertex.end() ? -1 : FoundPos->second;

				for (int32 Copy : Entry.second)
				{
					Evidence.clear();
					Detailed.clear();
					for (int32 i = VertFaceStart[Copy]; i < VertFaceStart[Copy + 1]; ++i)
					{
						const int32 Face = VertFaceData[i];
						const std::array<int32, 3>& F = Cut.Faces[Face];
						for (int32 Corner = 0; Corner < 3; ++Corner)
						{
							const int32 U = F[Corner];
							if (U == Copy)
							{
								continue;
							}

							const FDupInfo& Dup = Cut.DupOf[U];
							int32 SideFaceId = -1;
							int32 Segment = -1;
							int32 Side = -1;
							if (Dup.Point >= 0 && Dup.Side >= 0)
							{
								Segment = Cut.EdgePoints[Dup.Point].Segment;
								Side = Dup.Side;
								SideFaceId = SideFace(Segment, Side);
							}
							else
							{
								const auto FoundEdge = Cut.PathRealEdges.find(MakeUEdge(PathVert, Copies.Original(U)));
								if (FoundEdge != Cut.PathRealEdges.end() && FoundEdge->second.Segment >= 0)
								{
									Segment = FoundEdge->second.Segment;
									Side = RealEdgeSide(Copy, U, Face, FoundEdge->second);
									SideFaceId = SideFace(Segment, Side);
								}
							}

							if (SideFaceId >= 0)
							{
								Evidence.push_back(SideFaceId);
								Detailed.push_back({Segment, Side, SideFaceId});
							}
						}
					}

					std::sort(Evidence.begin(), Evidence.end());
					Evidence.erase(std::unique(Evidence.begin(), Evidence.end()), Evidence.end());
					if (Evidence.empty())
					{
						continue;
					}

					// No coarse vertex at this position in any evidenced face: a snapped/aliased real vertex, a tear
					// extension's boundary point, or the long side of a T-junction -- project instead
					bool bHaveCoarseVertex = false;
					for (int32 Face : Evidence)
					{
						bHaveCoarseVertex = bHaveCoarseVertex
							|| (Pos >= 0 && FCoarseSeamGraph::VertexAtPosition(*Coarse.F, Seams.PositionOf, Face, Pos) >= 0);
					}

					if (!bHaveCoarseVertex)
					{
						// Project onto the face most of the sector's evidence names. The evidence can still span both
						// lips (a lip whose vertex chain differs from the path's), and the two lips are coincident, so
						// distance cannot pick between them -- the count can.
						std::map<int32, int32> VotesPerFace;
						for (const std::array<int32, 3>& D : Detailed)
						{
							++VotesPerFace[D[2]];
						}

						int32 BestFace = -1;
						double BestDist = std::numeric_limits<double>::max();
						for (const std::pair<const int32, int32>& Entry : VotesPerFace)
						{
							Vec2 FaceUv;
							const double Dist = Coarse.Project(Cut.Pos[Copy], Entry.first, FaceUv);
							if (BestFace < 0 || Entry.second > VotesPerFace[BestFace]
								|| (Entry.second == VotesPerFace[BestFace] && Dist < BestDist))
							{
								BestFace = Entry.first;
								BestDist = Dist;
							}
						}

						Coarse.Project(Cut.Pos[Copy], BestFace, Uv[Copy]);
						Host[Copy] = BestFace;
						bResolved[Copy] = 1;
						continue;
					}

					// The coarse vertex copy most of the sector's evidence names; a lone face on a fold or a
					// sliver can misjudge its side, the sector as a whole does not. Evidence from a segment
					// INCIDENT to this position defines the sector; a duplicate of some other segment that merely
					// passes through the fan (sub-resolution coarse knots put several segments inside one fine
					// triangle) is a weaker witness.
					std::map<int32, int32> VotesPerVert;
					std::map<int32, int32> FaceOfVert;
					for (const std::array<int32, 3>& D : Detailed)
					{
						const int32 CoarseVert = FCoarseSeamGraph::VertexAtPosition(*Coarse.F, Seams.PositionOf, D[2], Pos);
						if (CoarseVert >= 0)
						{
							const std::vector<int32>& Incident = Seams.SegmentsAt[Pos];
							const bool bIncident = std::find(Incident.begin(), Incident.end(), D[0]) != Incident.end();
							VotesPerVert[CoarseVert] += bIncident ? GSeamUvIncidentVoteWeight : 1;
							FaceOfVert.emplace(CoarseVert, D[2]);
						}
					}

					int32 ChosenVert = -1;
					int32 ChosenFace = -1;
					for (const std::pair<const int32, int32>& Entry : VotesPerVert)
					{
						if (ChosenVert < 0 || Entry.second > VotesPerVert[ChosenVert])
						{
							ChosenVert = Entry.first;
							ChosenFace = FaceOfVert[Entry.first];
						}
					}

					if (ChosenVert < 0)
					{
						continue;
					}

					Uv[Copy] = Coarse.Uv->row(ChosenVert).transpose();
					Host[Copy] = ChosenFace;
					bResolved[Copy] = 1;
				}
			}
		}

		double Agreement01(int32 Vert, int32 Face) const
		{
			const double Denom = VertexNormal[Vert].norm() * CoarseFaceNormal[Face].norm();
			return Denom > 0.0 ? VertexNormal[Vert].dot(CoarseFaceNormal[Face]) / Denom : 0.0;
		}

		static double HostScore(double Dist, double Agreement)
		{
			if (Agreement >= GSeamUvGoodAgreement)
			{
				return Dist;
			}

			return Agreement > 0.0 ? Dist * GSeamUvWeakAgreementPenalty : Dist * GSeamUvWeakAgreementPenalty * GSeamUvWeakAgreementPenalty;
		}

		void BestScoring(int32 Vert, const std::vector<int32>& Candidates, int32& OutFace, double& OutScore, double& OutDist, Vec2& OutUv) const
		{
			for (int32 Face : Candidates)
			{
				if (!bCoarseFaceHostable[Face])
				{
					continue;
				}

				Vec2 FaceUv;
				const double Dist = Coarse.Project(Cut.Pos[Vert], Face, FaceUv);
				const double Score = HostScore(Dist, Agreement01(Vert, Face));
				if (Score < OutScore)
				{
					OutScore = Score;
					OutDist = Dist;
					OutFace = Face;
					OutUv = FaceUv;
				}
			}
		}

		void ResolveRestricted(int32 Vert, const std::vector<int32>& Layer, int32 CurrentLayer, std::vector<int32>& Scratch)
		{
			Scratch.clear();
			for (int32 i = NeighborStart[Vert]; i < NeighborStart[Vert + 1]; ++i)
			{
				const int32 N = NeighborData[i];
				if (N < 0)
				{
					break;
				}
				if (Layer[N] >= 0 && Layer[N] < CurrentLayer && Host[N] >= 0)
				{
					Dilate(Host[N], GSeamUvRestrictHops, Scratch);
				}
			}

			std::sort(Scratch.begin(), Scratch.end());
			Scratch.erase(std::unique(Scratch.begin(), Scratch.end()), Scratch.end());

			// Ranked by distance among candidates whose orientation agrees with the vertex's; a few coarse hops
			// (or plain distance) can reach a neighbouring layer that is nearer but oblique or opposite
			int32 BestFace = -1;
			double BestScore = std::numeric_limits<double>::max();
			double BestDist = std::numeric_limits<double>::max();
			Vec2 BestUv = Vec2::Zero();
			BestScoring(Vert, Scratch, BestFace, BestScore, BestDist, BestUv);

			// Only an implausibly far restricted host (a drifted propagation) may be overridden, and then by
			// the best-SCORING face around the geometrically nearest one -- the nearest face itself can be an
			// oblique neighbouring layer while the right one sits a hop away.
			int32 GlobalFace = -1;
			Vec3 GlobalBary;
			double GlobalDistSq = 0.0;
			const bool bImplausible = BestFace < 0 || BestDist > GSeamUvCascadeFrac * CoarseFaceSize[BestFace];
			if (bImplausible && !bSeamNeighbour[Vert] && GlobalClosest(Vert, GlobalFace, GlobalBary, GlobalDistSq))
			{
				std::vector<int32> Around;
				Dilate(GlobalFace, GSeamUvRestrictHops, Around);
				int32 AltFace = -1;
				double AltScore = std::numeric_limits<double>::max();
				double AltDist = std::numeric_limits<double>::max();
				Vec2 AltUv = Vec2::Zero();
				BestScoring(Vert, Around, AltFace, AltScore, AltDist, AltUv);
				if (AltFace >= 0 && AltScore * GSeamUvRestrictSlack < BestScore)
				{
					BestFace = AltFace;
					BestUv = AltUv;
				}
			}

			if (BestFace >= 0)
			{
				Uv[Vert] = BestUv;
				Host[Vert] = BestFace;
				bResolved[Vert] = 1;
				EvaluateDisplacement(Vert);
			}
		}

		void EvaluateDisplacement(int32 Vert)
		{
			if (Field == nullptr)
			{
				return;
			}

			const int32 Face = Host[Vert];
			const int32 Piece = Face >= 0 && Face < static_cast<int32>(Field->PieceOfFace.size()) ? Field->PieceOfFace[Face] : INDEX_NONE;
			if (Piece == INDEX_NONE)
			{
				Guard[Vert] = EFieldTransferGuard::NoPiece;
				return;
			}

			const FCarriedPiece& Carried = Field->Pieces[Piece];
			int32 Leaf = LocatePieceLeaf(Carried, Cut.Pos[Vert]);
			if (Leaf == INDEX_NONE)
			{
				Guard[Vert] = EFieldTransferGuard::NoLeaf;
				return;
			}

			// Other sheet? Read through the leaf of an incident face's centroid instead
			const Vec3 HostA = Coarse.Corner(Face, 0);
			const Vec3 HostB = Coarse.Corner(Face, 1);
			const Vec3 HostC = Coarse.Corner(Face, 2);
			if (!Field->SharesSheet(Piece, Leaf, Face, HostA, HostB, HostC))
			{
				Leaf = INDEX_NONE;
				for (int32 i = VertFaceStart[Vert]; i < VertFaceStart[Vert + 1] && Leaf == INDEX_NONE; ++i)
				{
					const std::array<int32, 3>& F = Cut.Faces[VertFaceData[i]];
					const Vec3 Centroid = (Cut.Pos[F[0]] + Cut.Pos[F[1]] + Cut.Pos[F[2]]) / 3.0;
					const int32 Candidate = LocatePieceLeaf(Carried, Centroid);
					if (Candidate != INDEX_NONE && Field->SharesSheet(Piece, Candidate, Face, HostA, HostB, HostC))
					{
						Leaf = Candidate;
					}
				}
				if (Leaf == INDEX_NONE)
				{
					Guard[Vert] = EFieldTransferGuard::Sheet;
					return;
				}
			}

			Vec2 FieldUv = Vec2::Zero();
			bool bDetermined = false;
			if (!EvaluatePieceField(Carried, Leaf, Cut.Pos[Vert], FieldUv, bDetermined))
			{
				Guard[Vert] = EFieldTransferGuard::NoLeaf;
				return;
			}
			if (!bDetermined)
			{
				Guard[Vert] = EFieldTransferGuard::Undetermined;
				return;
			}

			const Vec2 D = FieldUv - Uv[Vert];
			if (D.norm() > GFieldTransferMaxDisplacement * Field->FaceUvSize[Face])
			{
				Guard[Vert] = EFieldTransferGuard::Magnitude;
				return;
			}

			Displacement[Vert] = D;
			Guard[Vert] = EFieldTransferGuard::Displaced;
		}

		void AssignOriginals(const FTriBVH& CoarseBvh)
		{
			const int32 NumVerts = static_cast<int32>(Cut.Pos.size());
			std::vector<int32> Layer(NumVerts, -1);
			std::vector<int32> Frontier;
			bSeamNeighbour.assign(NumVerts, 0);
			for (int32 Vert = 0; Vert < NumVerts; ++Vert)
			{
				if (bResolved[Vert])
				{
					Layer[Vert] = 0;
					Frontier.push_back(Vert);
					for (int32 i = NeighborStart[Vert]; i < NeighborStart[Vert + 1] && NeighborData[i] >= 0; ++i)
					{
						bSeamNeighbour[NeighborData[i]] = 1;
					}
				}
			}

			int32 NextUnvisited = 0;
			int32 CurrentLayer = 0;
			while (true)
			{
				if (Frontier.empty())
				{
					// Another connected component, or one no seam touches: seed it globally and keep propagating
					while (NextUnvisited < NumVerts && Layer[NextUnvisited] >= 0)
					{
						++NextUnvisited;
					}
					if (NextUnvisited >= NumVerts)
					{
						break;
					}

					int32 Face = -1;
					Vec3 Bary;
					double DistSq = 0.0;
					if (GlobalClosest(NextUnvisited, Face, Bary, DistSq) && bCoarseFaceHostable[Face])
					{
						Uv[NextUnvisited] = Coarse.UvAt(Face, Bary);
						Host[NextUnvisited] = Face;
						bResolved[NextUnvisited] = 1;
						EvaluateDisplacement(NextUnvisited);
					}
					Layer[NextUnvisited] = CurrentLayer;
					Frontier.push_back(NextUnvisited);
				}

				std::vector<int32> Next;
				for (int32 Vert : Frontier)
				{
					for (int32 i = NeighborStart[Vert]; i < NeighborStart[Vert + 1]; ++i)
					{
						const int32 N = NeighborData[i];
						if (N < 0)
						{
							break;
						}
						if (Layer[N] < 0)
						{
							Layer[N] = CurrentLayer + 1;
							Next.push_back(N);
						}
					}
				}

				++CurrentLayer;
				const int32 LayerIndex = CurrentLayer;
				ParallelFor(static_cast<int32>(Next.size()), [this, &Next, &Layer, LayerIndex](int32 i)
				{
					std::vector<int32> Scratch;
					ResolveRestricted(Next[i], Layer, LayerIndex, Scratch);
				});

				Frontier = std::move(Next);
			}
		}

		void Run(const FTriBVH& InCoarseBvh)
		{
			const int32 NumVerts = static_cast<int32>(Cut.Pos.size());
			Uv.assign(NumVerts, Vec2::Zero());
			Host.assign(NumVerts, -1);
			bResolved.assign(NumVerts, 0);
			Displacement.assign(NumVerts, Vec2::Zero());
			Guard.assign(NumVerts, EFieldTransferGuard::Untouched);
			CoarseBvh = &InCoarseBvh;

			BuildAdjacency();
			AssignDuplicates();
			AssignSeamCopies();
			AssignOriginals(InCoarseBvh);
		}

		/** The side-keyed cut mesh */
		const FSeamCutMesh& Cut;

		/** Its sector copies */
		const FSectorCopies& Copies;

		/** The coarse seam graph the cut realizes */
		const FCoarseSeamGraph& Seams;

		/** The coarse mesh the UVs come from */
		const FCoarseSource& Coarse;

		/** Per ORIGINAL fine triangle, +1/-1: component winding relative to the coarse, indexed through FSeamCutMesh::FaceOrigin */
		const std::vector<double>& TriSense;

		/** Fine path vertex -> coarse position id, -1 for snapped/aliased real vertices */
		const std::unordered_map<int32, int32>& PositionOfPathVertex;

		/** Per cut vertex: its UV */
		std::vector<Vec2> Uv;

		/** Per cut vertex: the coarse face it read from, or -1 */
		std::vector<int32> Host;

		/** Per cut vertex: whether it has a UV */
		std::vector<char> bResolved;

		/** Per cut vertex: the solved field's uv minus its linear uv */
		std::vector<Vec2> Displacement;

		/** Per cut vertex: what its displacement is */
		std::vector<EFieldTransferGuard> Guard;

		/** Vertex -> start of its neighbours in NeighborData */
		std::vector<int32> NeighborStart;

		/** Neighbour vertices, per vertex sorted and -1-padded */
		std::vector<int32> NeighborData;

		/** Vertex -> start of its faces in VertFaceData */
		std::vector<int32> VertFaceStart;

		/** Incident faces, grouped by vertex */
		std::vector<int32> VertFaceData;

		/** Coarse face -> the face across each of its edges, -1 on a boundary or non-manifold edge */
		std::vector<std::array<int32, 3>> CoarseAcross;

		/** Area-weighted fine vertex normals in the coarse's orientation sense (TriSense applied) */
		std::vector<Vec3> VertexNormal;

		/** Unnormalized coarse face normals */
		std::vector<Vec3> CoarseFaceNormal;

		/** Per coarse face: whether it has UV area to host anything */
		std::vector<char> bCoarseFaceHostable;

		/** Per coarse face: its longest edge */
		std::vector<double> CoarseFaceSize;

		/** Vertices adjacent to a resolved seam-band vertex: side settled by connectivity, no distance override */
		std::vector<char> bSeamNeighbour;

		/** The coarse BVH, set by Run */
		const FTriBVH* CoarseBvh = nullptr;

		/** When set, global queries for a vertex use the coarse faces of its own fine component's match */
		const FComponentMatch* Components = nullptr;

		/** When set, hosted originals take the solved field's uv */
		const FFieldTransferSource* Field = nullptr;
	};
}
