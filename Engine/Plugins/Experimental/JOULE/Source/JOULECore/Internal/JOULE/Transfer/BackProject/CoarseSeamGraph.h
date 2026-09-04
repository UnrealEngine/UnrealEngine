// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Cuts/Topology.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <set>
#include <vector>

namespace JOULE
{
	inline constexpr double GSeamPositionQuantum = 1e-5;
	inline constexpr double GSeamUvDifferTol = 1e-3;
	inline constexpr double GSeamHairlineEdgeFrac = 0.5;
	inline constexpr double GSeamHairlineRelTol = 2e-4;
	inline constexpr double GSeamTJunctionRelTol = 0.05;
	inline constexpr double GSeamTJunctionAbsTol = 1e-4;
	inline constexpr double GSeamChainPairRelTol = 1.0;

	struct FSeamBoundaryEdge
	{
		/** Start position in the face's winding order */
		int32 PosFrom = -1;

		/** End position in the face's winding order */
		int32 PosTo = -1;

		/** The one face on the edge */
		int32 Face = -1;
	};

	struct FSeamSegment
	{
		/** Lower position id */
		int32 PosA = -1;

		/** Higher position id */
		int32 PosB = -1;

		/** Face whose winding traverses PosA -> PosB */
		int32 FaceLeft = -1;

		/** Face whose winding traverses PosB -> PosA */
		int32 FaceRight = -1;
	};

	struct FSeamEdgeCopy
	{
		/** Vertex at the lower position */
		int32 VertA = -1;

		/** Vertex at the higher position */
		int32 VertB = -1;

		/** UV of VertA */
		Vec2 UvA = Vec2::Zero();

		/** UV of VertB */
		Vec2 UvB = Vec2::Zero();
	};

	struct FCoarseSeamGraph
	{
		int32 Degree(int32 Pos) const
		{
			return static_cast<int32>(SegmentsAt[Pos].size());
		}

		bool IsSeamPosition(int32 Pos) const
		{
			return !SegmentsAt[Pos].empty();
		}

		bool IsOpenTip(int32 Pos) const
		{
			return Degree(Pos) == 1 && VertsAt[Pos].size() >= 2 && PositionUvSpread[Pos] > GSeamUvDifferTol;
		}

		int32 AddExtension(int32 TipPos, const Vec3& BoundaryPoint)
		{
			if (!IsOpenTip(TipPos))
			{
				return -1;
			}

			const FSeamSegment& Incident = Segments[SegmentsAt[TipPos][0]];
			const bool bIntoTip = Incident.PosB == TipPos;

			const int32 NewPos = static_cast<int32>(Positions.size());
			Positions.push_back(BoundaryPoint);
			VertsAt.emplace_back();
			PositionUvSpread.push_back(0.0);
			SegmentsAt.emplace_back();

			FSeamSegment Extension;
			Extension.PosA = TipPos;
			Extension.PosB = NewPos;
			Extension.FaceLeft = bIntoTip ? Incident.FaceLeft : Incident.FaceRight;
			Extension.FaceRight = bIntoTip ? Incident.FaceRight : Incident.FaceLeft;

			const int32 Seg = static_cast<int32>(Segments.size());
			Segments.push_back(Extension);
			SegmentOfPositions.emplace(MakeUEdge(TipPos, NewPos), Seg);
			SegmentsAt[TipPos].push_back(Seg);
			SegmentsAt[NewPos].push_back(Seg);

			return Seg;
		}

		static int32 VertexAtPosition(const MatXi& F, const std::vector<int32>& PositionOf, int32 Face, int32 Pos)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 Vert = F(Face, Corner);
				if (PositionOf[Vert] == Pos)
				{
					return Vert;
				}
			}

			return -1;
		}

		void Build(const MatX& Rest, const MatXi& F, const MatX& Uv, const std::vector<std::array<Vec3, 2>>* SourceBoundary = nullptr)
		{
			const int32 NumVerts = static_cast<int32>(Rest.rows());
			const int32 NumFaces = static_cast<int32>(F.rows());

			PositionOf.assign(NumVerts, -1);
			Positions.clear();
			VertsAt.clear();

			std::vector<char> IsBoundaryVert(NumVerts, 0);
			std::vector<double> MinBoundaryEdge(NumVerts, std::numeric_limits<double>::max());
			{
				std::map<FUEdge, int32> FaceCount;
				for (int32 Face = 0; Face < NumFaces; ++Face)
				{
					for (int32 Corner = 0; Corner < 3; ++Corner)
					{
						++FaceCount[MakeUEdge(F(Face, Corner), F(Face, (Corner + 1) % 3))];
					}
				}
				for (const std::pair<const FUEdge, int32>& Entry : FaceCount)
				{
					if (Entry.second == 1)
					{
						IsBoundaryVert[Entry.first.U] = 1;
						IsBoundaryVert[Entry.first.V] = 1;
						const double Len = (Rest.row(Entry.first.U) - Rest.row(Entry.first.V)).norm();
						MinBoundaryEdge[Entry.first.U] = std::min(MinBoundaryEdge[Entry.first.U], Len);
						MinBoundaryEdge[Entry.first.V] = std::min(MinBoundaryEdge[Entry.first.V], Len);
					}
				}
			}

			const Vec3 BoxLo = Rest.colwise().minCoeff().transpose();
			const Vec3 BoxHi = Rest.colwise().maxCoeff().transpose();
			const double HairlineTol = GSeamHairlineRelTol * (BoxHi - BoxLo).norm();
			const double CellSize = std::max(HairlineTol, GSeamPositionQuantum);

			// Cell -> position ids of the boundary vertices in it, and per position the shortest boundary edge at it
			std::map<std::array<int64, 3>, std::vector<int32>> Cells;
			std::vector<double> PositionMinEdge;
			std::map<std::array<int64, 3>, int32> ExactIds;
			for (int32 Vert = 0; Vert < NumVerts; ++Vert)
			{
				const Vec3 P = Rest.row(Vert).transpose();
				std::array<int64, 3> Key;
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					Key[Axis] = static_cast<int64>(std::llround(P(Axis) / GSeamPositionQuantum));
				}

				int32 Pos = -1;
				const auto FoundExact = ExactIds.find(Key);
				if (FoundExact != ExactIds.end())
				{
					Pos = FoundExact->second;
				}
				else if (IsBoundaryVert[Vert])
				{
					std::array<int64, 3> Cell;
					for (int32 Axis = 0; Axis < 3; ++Axis)
					{
						Cell[Axis] = static_cast<int64>(std::floor(P(Axis) / CellSize));
					}
					for (int64 Dx = -1; Dx <= 1 && Pos < 0; ++Dx)
					{
						for (int64 Dy = -1; Dy <= 1 && Pos < 0; ++Dy)
						{
							for (int64 Dz = -1; Dz <= 1 && Pos < 0; ++Dz)
							{
								const auto FoundCell = Cells.find({Cell[0] + Dx, Cell[1] + Dy, Cell[2] + Dz});
								if (FoundCell == Cells.end())
								{
									continue;
								}
								for (int32 Other : FoundCell->second)
								{
									const double Gap = (Positions[Other] - P).norm();
									if (Gap <= HairlineTol && Gap <= GSeamHairlineEdgeFrac * std::min(MinBoundaryEdge[Vert], PositionMinEdge[Other]))
									{
										Pos = Other;
										break;
									}
								}
							}
						}
					}
					if (Pos < 0)
					{
						Pos = static_cast<int32>(Positions.size());
						Positions.push_back(P);
						VertsAt.emplace_back();
						PositionMinEdge.push_back(MinBoundaryEdge[Vert]);
						Cells[Cell].push_back(Pos);
					}
					else
					{
						PositionMinEdge[Pos] = std::min(PositionMinEdge[Pos], MinBoundaryEdge[Vert]);
					}
					ExactIds.emplace(Key, Pos);
				}
				else
				{
					Pos = static_cast<int32>(Positions.size());
					Positions.push_back(P);
					VertsAt.emplace_back();
					PositionMinEdge.push_back(std::numeric_limits<double>::max());
					ExactIds.emplace(Key, Pos);
				}

				PositionOf[Vert] = Pos;
				VertsAt[Pos].push_back(Vert);
			}

			PositionUvSpread.assign(Positions.size(), 0.0);
			for (int32 Pos = 0; Pos < static_cast<int32>(Positions.size()); ++Pos)
			{
				const std::vector<int32>& Verts = VertsAt[Pos];
				for (int32 i = 0; i < static_cast<int32>(Verts.size()); ++i)
				{
					for (int32 j = i + 1; j < static_cast<int32>(Verts.size()); ++j)
					{
						PositionUvSpread[Pos] = std::max(PositionUvSpread[Pos], (Uv.row(Verts[i]) - Uv.row(Verts[j])).norm());
					}
				}
			}

			std::map<FUEdge, int32> FacesOnVidEdge;
			std::map<FUEdge, FSeamBoundaryEdge> DirectedVidEdge;
			for (int32 Face = 0; Face < NumFaces; ++Face)
			{
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const int32 A = F(Face, Corner);
					const int32 B = F(Face, (Corner + 1) % 3);
					++FacesOnVidEdge[MakeUEdge(A, B)];
					DirectedVidEdge[MakeUEdge(A, B)] = FSeamBoundaryEdge{PositionOf[A], PositionOf[B], Face};
				}
			}

			std::map<FUEdge, std::vector<FSeamEdgeCopy>> Copies;
			for (int32 Face = 0; Face < NumFaces; ++Face)
			{
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const int32 A = F(Face, Corner);
					const int32 B = F(Face, (Corner + 1) % 3);
					const int32 PosA = PositionOf[A];
					const int32 PosB = PositionOf[B];
					if (PosA == PosB || FacesOnVidEdge[MakeUEdge(A, B)] != 1)
					{
						continue;
					}

					const FUEdge Key = MakeUEdge(PosA, PosB);
					FSeamEdgeCopy Copy;
					if (PosA < PosB)
					{
						Copy = FSeamEdgeCopy{A, B, Uv.row(A).transpose(), Uv.row(B).transpose()};
					}
					else
					{
						Copy = FSeamEdgeCopy{B, A, Uv.row(B).transpose(), Uv.row(A).transpose()};
					}

					std::vector<FSeamEdgeCopy>& List = Copies[Key];
					bool bKnown = false;
					for (const FSeamEdgeCopy& Known : List)
					{
						if (Known.VertA == Copy.VertA && Known.VertB == Copy.VertB)
						{
							bKnown = true;
							break;
						}
					}
					if (!bKnown)
					{
						List.push_back(Copy);
					}
				}
			}

			const auto UvDiffers = [](const std::vector<FSeamEdgeCopy>& List)
			{
				for (int32 i = 0; i < static_cast<int32>(List.size()); ++i)
				{
					for (int32 j = i + 1; j < static_cast<int32>(List.size()); ++j)
					{
						if ((List[i].UvA - List[j].UvA).norm() > GSeamUvDifferTol
							|| (List[i].UvB - List[j].UvB).norm() > GSeamUvDifferTol)
						{
							return true;
						}
					}
				}
				return false;
			};

			Segments.clear();
			SegmentOfPositions.clear();
			for (const std::pair<const FUEdge, std::vector<FSeamEdgeCopy>>& Entry : Copies)
			{
				const std::vector<FSeamEdgeCopy>& List = Entry.second;
				if (List.size() < 2 || !UvDiffers(List))
				{
					continue;
				}

				FSeamSegment Segment;
				Segment.PosA = Entry.first.U;
				Segment.PosB = Entry.first.V;
				SegmentOfPositions.emplace(Entry.first, static_cast<int32>(Segments.size()));
				Segments.push_back(Segment);
			}

			NumSourceBoundarySegments = 0;
			if (SourceBoundary != nullptr)
			{
				std::set<FUEdge> SourceKeys;
				for (const std::array<Vec3, 2>& Edge : *SourceBoundary)
				{
					int32 Pos[2] = {-1, -1};
					for (int32 End = 0; End < 2; ++End)
					{
						std::array<int64, 3> Key;
						for (int32 Axis = 0; Axis < 3; ++Axis)
						{
							Key[Axis] = static_cast<int64>(std::llround(Edge[End](Axis) / GSeamPositionQuantum));
						}
						const auto Found = ExactIds.find(Key);
						Pos[End] = Found != ExactIds.end() ? Found->second : -1;
					}
					if (Pos[0] >= 0 && Pos[1] >= 0 && Pos[0] != Pos[1])
					{
						SourceKeys.insert(MakeUEdge(Pos[0], Pos[1]));
					}
				}

				std::vector<FSeamSegment> Kept;
				for (const FSeamSegment& Segment : Segments)
				{
					if (SourceKeys.count(MakeUEdge(Segment.PosA, Segment.PosB)))
					{
						++NumSourceBoundarySegments;
						continue;
					}
					Kept.push_back(Segment);
				}
				Segments = std::move(Kept);
				SegmentOfPositions.clear();
				for (int32 Seg = 0; Seg < static_cast<int32>(Segments.size()); ++Seg)
				{
					SegmentOfPositions.emplace(MakeUEdge(Segments[Seg].PosA, Segments[Seg].PosB), Seg);
				}
			}

			NumSideAnomalies = 0;
			std::vector<int32> LeftCount(Segments.size(), 0);
			std::vector<int32> RightCount(Segments.size(), 0);
			for (int32 Face = 0; Face < NumFaces; ++Face)
			{
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const int32 PosA = PositionOf[F(Face, Corner)];
					const int32 PosB = PositionOf[F(Face, (Corner + 1) % 3)];
					if (PosA == PosB)
					{
						continue;
					}

					const auto Found = SegmentOfPositions.find(MakeUEdge(PosA, PosB));
					if (Found == SegmentOfPositions.end() || FacesOnVidEdge[MakeUEdge(F(Face, Corner), F(Face, (Corner + 1) % 3))] != 1)
					{
						continue;
					}

					FSeamSegment& Segment = Segments[Found->second];
					if (PosA == Segment.PosA)
					{
						Segment.FaceLeft = Face;
						++LeftCount[Found->second];
					}
					else
					{
						Segment.FaceRight = Face;
						++RightCount[Found->second];
					}
				}
			}

			for (int32 Seg = 0; Seg < static_cast<int32>(Segments.size()); ++Seg)
			{
				if (LeftCount[Seg] != 1 || RightCount[Seg] != 1)
				{
					++NumSideAnomalies;
				}
			}

			PairTJunctions(Copies, FacesOnVidEdge, DirectedVidEdge);

			SegmentsAt.assign(Positions.size(), {});
			for (int32 Seg = 0; Seg < static_cast<int32>(Segments.size()); ++Seg)
			{
				SegmentsAt[Segments[Seg].PosA].push_back(Seg);
				SegmentsAt[Segments[Seg].PosB].push_back(Seg);
			}
		}

		void PairTJunctions(const std::map<FUEdge, std::vector<FSeamEdgeCopy>>& Copies,
		                    const std::map<FUEdge, int32>& FacesOnVidEdge,
		                    const std::map<FUEdge, FSeamBoundaryEdge>& DirectedVidEdge)
		{
			std::vector<FSeamBoundaryEdge> Unmatched;
			for (const std::pair<const FUEdge, std::vector<FSeamEdgeCopy>>& Entry : Copies)
			{
				if (Entry.second.size() != 1)
				{
					continue;
				}

				const FUEdge VidEdge = MakeUEdge(Entry.second[0].VertA, Entry.second[0].VertB);
				const auto FoundCount = FacesOnVidEdge.find(VidEdge);
				const auto FoundDirected = DirectedVidEdge.find(VidEdge);
				if (FoundCount != FacesOnVidEdge.end() && FoundCount->second == 1 && FoundDirected != DirectedVidEdge.end())
				{
					Unmatched.push_back(FoundDirected->second);
				}
			}

			NumTJunctionSegments = 0;
			NumUnmatchedLipEdges = static_cast<int32>(Unmatched.size());
			std::vector<char> Consumed(Unmatched.size(), 0);
			PairChains(Unmatched, Consumed);

			for (int32 i = 0; i < static_cast<int32>(Unmatched.size()); ++i)
			{
				if (Consumed[i])
				{
					continue;
				}
				const FSeamBoundaryEdge& Long = Unmatched[i];
				const Vec3& A = Positions[Long.PosFrom];
				const Vec3 D = Positions[Long.PosTo] - A;
				const double LenSq = D.squaredNorm();
				if (LenSq <= 0.0)
				{
					continue;
				}
				const double Tol = std::max(GSeamTJunctionAbsTol, GSeamTJunctionRelTol * std::sqrt(LenSq));

				struct FSplit
				{
					/** Parameter along the long edge */
					double T = 0.0;

					/** The position */
					int32 Pos = -1;
				};
				std::vector<FSplit> Splits;
				for (int32 j = 0; j < static_cast<int32>(Unmatched.size()); ++j)
				{
					if (j == i || Consumed[j])
					{
						continue;
					}

					for (int32 Pos : { Unmatched[j].PosFrom, Unmatched[j].PosTo })
					{
						if (Pos == Long.PosFrom || Pos == Long.PosTo)
						{
							continue;
						}

						const double T = (Positions[Pos] - A).dot(D) / LenSq;
						if (T <= 0.0 || T >= 1.0 || (Positions[Pos] - (A + T * D)).norm() > Tol)
						{
							continue;
						}

						bool bKnown = false;
						for (const FSplit& Known : Splits)
						{
							bKnown = bKnown || Known.Pos == Pos;
						}
						if (!bKnown)
						{
							Splits.push_back(FSplit{T, Pos});
						}
					}
				}

				if (Splits.empty())
				{
					continue;
				}

				std::sort(Splits.begin(), Splits.end(), [](const FSplit& X, const FSplit& Y)
				{
					return X.T < Y.T;
				});

				std::vector<int32> Chain;
				Chain.push_back(Long.PosFrom);
				for (const FSplit& Split : Splits)
				{
					Chain.push_back(Split.Pos);
				}
				Chain.push_back(Long.PosTo);

				for (int32 k = 0; k + 1 < static_cast<int32>(Chain.size()); ++k)
				{
					const int32 From = Chain[k];
					const int32 To = Chain[k + 1];
					const FUEdge Key = MakeUEdge(From, To);
					if (SegmentOfPositions.count(Key))
					{
						continue;
					}

					const FSeamBoundaryEdge* Other = nullptr;
					for (int32 c = 0; c < static_cast<int32>(Unmatched.size()); ++c)
					{
						const FSeamBoundaryEdge& Candidate = Unmatched[c];
						if (!Consumed[c] && ((Candidate.PosFrom == From && Candidate.PosTo == To) || (Candidate.PosFrom == To && Candidate.PosTo == From)))
						{
							Other = &Candidate;
							break;
						}
					}
					if (Other == nullptr)
					{
						continue;
					}

					// The long side traverses From -> To in its face's winding; left iff that is PosA -> PosB
					FSeamSegment Segment;
					Segment.PosA = Key.U;
					Segment.PosB = Key.V;
					(From == Key.U ? Segment.FaceLeft : Segment.FaceRight) = Long.Face;
					(Other->PosFrom == Key.U ? Segment.FaceLeft : Segment.FaceRight) = Other->Face;
					if (Segment.FaceLeft < 0 || Segment.FaceRight < 0)
					{
						++NumSideAnomalies;
						continue;
					}

					SegmentOfPositions.emplace(Key, static_cast<int32>(Segments.size()));
					Segments.push_back(Segment);
					++NumTJunctionSegments;
				}
			}
		}

		void PairChains(const std::vector<FSeamBoundaryEdge>& Unmatched, std::vector<char>& OutConsumed)
		{
			// Only two loose ends of the matched tear graph may be bridged: a position with two coarse copies
			// and exactly one segment so far. Bridging into a position already carrying its full complement of
			// segments gives the fine mesh more sectors there than the coarse has copies.
			std::vector<int32> DegreeNow(Positions.size(), 0);
			for (const FSeamSegment& Segment : Segments)
			{
				++DegreeNow[Segment.PosA];
				++DegreeNow[Segment.PosB];
			}
			const auto IsLooseEnd = [this, &DegreeNow](int32 Pos)
			{
				return DegreeNow[Pos] == 1 && VertsAt[Pos].size() >= 2 && PositionUvSpread[Pos] > GSeamUvDifferTol;
			};

			std::map<int32, std::vector<int32>> EdgesAtPos;
			for (int32 i = 0; i < static_cast<int32>(Unmatched.size()); ++i)
			{
				EdgesAtPos[Unmatched[i].PosFrom].push_back(i);
				EdgesAtPos[Unmatched[i].PosTo].push_back(i);
			}

			const auto IsAnchor = [this, &EdgesAtPos](int32 Pos)
			{
				return VertsAt[Pos].size() >= 2 || EdgesAtPos[Pos].size() != 2;
			};

			struct FChain
			{
				void Orient(int32 NewStart)
				{
					if (Start == NewStart)
					{
						return;
					}
					std::reverse(Path.begin(), Path.end());
					std::reverse(EdgeFaces.begin(), EdgeFaces.end());
					std::reverse(bLeftOfTraversal.begin(), bLeftOfTraversal.end());
					for (char& Left : bLeftOfTraversal)
					{
						Left = Left ? 0 : 1;
					}
					std::swap(Start, End);
				}

				/** Anchor the traversal starts at */
				int32 Start = -1;

				/** Anchor it ends at */
				int32 End = -1;

				/** Positions from Start to End */
				std::vector<int32> Path;

				/** EdgeFaces[i] borders (Path[i], Path[i+1]) */
				std::vector<int32> EdgeFaces;

				/** Index into Unmatched per edge */
				std::vector<int32> EdgeIds;

				/** Whether EdgeFaces[i]'s winding runs Path[i] -> Path[i+1], i.e. lies left of the traversal */
				std::vector<char> bLeftOfTraversal;

				/** Summed edge length */
				double Length = 0.0;
			};

			const auto PointToChain = [this](const Vec3& P, const FChain& Chain)
			{
				double Best = std::numeric_limits<double>::max();
				for (int32 k = 0; k + 1 < static_cast<int32>(Chain.Path.size()); ++k)
				{
					const Vec3& A = Positions[Chain.Path[k]];
					const Vec3 D = Positions[Chain.Path[k + 1]] - A;
					const double LenSq = D.squaredNorm();
					const double T = LenSq > 0.0 ? std::clamp((P - A).dot(D) / LenSq, 0.0, 1.0) : 0.0;
					Best = std::min(Best, (P - (A + T * D)).norm());
				}
				return Best;
			};

			std::vector<char> Used(Unmatched.size(), 0);
			std::map<FUEdge, std::vector<FChain>> ChainsByAnchors;
			for (int32 i = 0; i < static_cast<int32>(Unmatched.size()); ++i)
			{
				if (Used[i])
				{
					continue;
				}

				const int32 StartCandidates[2] = { Unmatched[i].PosFrom, Unmatched[i].PosTo };
				int32 Start = -1;
				for (int32 Pos : StartCandidates)
				{
					if (IsAnchor(Pos))
					{
						Start = Pos;
						break;
					}
				}
				if (Start < 0)
				{
					continue;
				}

				FChain Chain;
				Chain.Start = Start;
				Chain.Path.push_back(Start);

				int32 Cur = Start;
				int32 Edge = i;
				for (int32 Guard = 0; Guard < static_cast<int32>(Unmatched.size()); ++Guard)
				{
					Used[Edge] = 1;
					const int32 Next = Unmatched[Edge].PosFrom == Cur ? Unmatched[Edge].PosTo : Unmatched[Edge].PosFrom;
					Chain.Length += (Positions[Next] - Positions[Cur]).norm();
					Chain.Path.push_back(Next);
					Chain.EdgeFaces.push_back(Unmatched[Edge].Face);
					Chain.EdgeIds.push_back(Edge);
					Chain.bLeftOfTraversal.push_back(Unmatched[Edge].PosFrom == Cur ? 1 : 0);
					if (IsAnchor(Next))
					{
						Chain.End = Next;
						break;
					}

					const std::vector<int32>& AtNext = EdgesAtPos[Next];
					const int32 Onward = AtNext[0] == Edge ? AtNext[1] : AtNext[0];
					if (Used[Onward])
					{
						break;
					}
					Cur = Next;
					Edge = Onward;
				}

				if (Chain.End >= 0 && Chain.End != Chain.Start)
				{
					ChainsByAnchors[MakeUEdge(Chain.Start, Chain.End)].push_back(Chain);
					++NumChains;
				}
			}

			for (const std::pair<const FUEdge, std::vector<FChain>>& Entry : ChainsByAnchors)
			{
				const FUEdge& Key = Entry.first;
				if (Entry.second.size() != 2 || SegmentOfPositions.count(Key) || !IsLooseEnd(Key.U) || !IsLooseEnd(Key.V))
				{
					++NumChainPairsRejected;
					continue;
				}

				const FChain& C0 = Entry.second[0];
				const FChain& C1 = Entry.second[1];
				const double Tol = GSeamChainPairRelTol * std::min(C0.Length, C1.Length);
				bool bClose = true;
				for (int32 Pos : C0.Path)
				{
					bClose = bClose && PointToChain(Positions[Pos], C1) <= Tol;
				}
				for (int32 Pos : C1.Path)
				{
					bClose = bClose && PointToChain(Positions[Pos], C0) <= Tol;
				}
				if (!bClose)
				{
					continue;
				}

				// The finer lip becomes the path, one sub-segment per edge; each takes the other lip's face
				// whose edge midpoint is nearest, so a duplicate anywhere along the stretch projects onto a
				// face that actually borders it (a single face for the whole stretch clamps far duplicates).
				FChain Fine = C0.Path.size() >= C1.Path.size() ? C0 : C1;
				FChain Other = C0.Path.size() >= C1.Path.size() ? C1 : C0;
				Fine.Orient(Key.U);
				Other.Orient(Key.U);

				std::vector<Vec3> OtherMid(Other.EdgeFaces.size());
				for (int32 j = 0; j < static_cast<int32>(Other.EdgeFaces.size()); ++j)
				{
					OtherMid[j] = 0.5 * (Positions[Other.Path[j]] + Positions[Other.Path[j + 1]]);
				}

				bool bAllSided = true;
				std::vector<FSeamSegment> Subs;
				for (int32 i = 0; i < static_cast<int32>(Fine.EdgeFaces.size()); ++i)
				{
					const int32 From = Fine.Path[i];
					const int32 To = Fine.Path[i + 1];
					const Vec3 Mid = 0.5 * (Positions[From] + Positions[To]);
					int32 Nearest = 0;
					for (int32 j = 1; j < static_cast<int32>(OtherMid.size()); ++j)
					{
						if ((OtherMid[j] - Mid).squaredNorm() < (OtherMid[Nearest] - Mid).squaredNorm())
						{
							Nearest = j;
						}
					}

					const FUEdge SubKey = MakeUEdge(From, To);
					if (SegmentOfPositions.count(SubKey))
					{
						continue;
					}

					// Both lips are traversed Key.U -> Key.V; left of PosA -> PosB iff (left of traversal) == (From is PosA)
					const bool bAlongAB = From == SubKey.U;
					FSeamSegment Sub;
					Sub.PosA = SubKey.U;
					Sub.PosB = SubKey.V;
					((Fine.bLeftOfTraversal[i] != 0) == bAlongAB ? Sub.FaceLeft : Sub.FaceRight) = Fine.EdgeFaces[i];
					((Other.bLeftOfTraversal[Nearest] != 0) == bAlongAB ? Sub.FaceLeft : Sub.FaceRight) = Other.EdgeFaces[Nearest];
					bAllSided = bAllSided && Sub.FaceLeft >= 0 && Sub.FaceRight >= 0;
					Subs.push_back(Sub);
				}

				if (!bAllSided)
				{
					++NumSideAnomalies;
					continue;
				}

				for (const FSeamSegment& Sub : Subs)
				{
					SegmentOfPositions.emplace(MakeUEdge(Sub.PosA, Sub.PosB), static_cast<int32>(Segments.size()));
					Segments.push_back(Sub);
					++NumTJunctionSegments;
				}
				for (int32 Edge : C0.EdgeIds)
				{
					OutConsumed[Edge] = 1;
				}
				for (int32 Edge : C1.EdgeIds)
				{
					OutConsumed[Edge] = 1;
				}
			}
		}

		/** Coarse vertex -> position id (dense, every coarse vertex) */
		std::vector<int32> PositionOf;

		/** Position id -> rest position */
		std::vector<Vec3> Positions;

		/** Position id -> coarse vertices there */
		std::vector<std::vector<int32>> VertsAt;

		/** Position id -> largest UV distance between the coarse copies there (0 for a single copy) */
		std::vector<double> PositionUvSpread;

		/** The torn edges, as position pairs with their side faces */
		std::vector<FSeamSegment> Segments;

		/** (PosA, PosB) -> segment index */
		std::map<FUEdge, int32> SegmentOfPositions;

		/** Position id -> incident segments (empty off the seam) */
		std::vector<std::vector<int32>> SegmentsAt;

		/** Segments that did not end up with exactly one left and one right face */
		int32 NumSideAnomalies = 0;

		/** Segments recovered from tears whose two sides carry different vertex chains */
		int32 NumTJunctionSegments = 0;

		/** Boundary lip edges with no coincident twin (single-copy), before chain pairing */
		int32 NumUnmatchedLipEdges = 0;

		/** Unmatched lip chains found between two anchors */
		int32 NumChains = 0;

		/** Anchor pairs whose chains could not be paired */
		int32 NumChainPairsRejected = 0;

		/** Detected lip pairs that were already boundary edges of the source (see Build's SourceBoundary) */
		int32 NumSourceBoundarySegments = 0;
	};
}
