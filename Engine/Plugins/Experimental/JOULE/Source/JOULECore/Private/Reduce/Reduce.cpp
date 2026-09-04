// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Internal/JOULE/Reduce/Reduce.h"
#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "JOULECore/Internal/JOULE/Core/Grid.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Reduce/Envelope.h"
#include "JOULECore/Internal/JOULE/Reduce/Quadric.h"
#include "JOULECore/Internal/JOULE/Reduce/WorkMesh.h"
#include "JOULECore/Internal/JOULE/Reduce/CollapseEngine.h"
#include "Async/ParallelFor.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <limits>
#include <map>
#include <unordered_map>
#include <vector>

static constexpr double GCrackTolRel = 2e-5;
static constexpr double GTJuncTolRel = 1e-5;
static constexpr int32 GCrackPasses = 4;
static constexpr int32 GTJuncRounds = 6;
static constexpr double GTJuncCellRel = 8.0;
static constexpr double GTJuncSegMinRel = 0.01;
static constexpr double GRepairAreaFloorRel = 1e-6;
static constexpr int32 GFillMaxEdges = 64;
static constexpr double GFillExtentFrac = 0.02;
static constexpr double GFillFlatMax = 0.15;
static constexpr double GSigmaN = 0.05;
static constexpr double GSigmaPRel = 0.1;
static constexpr double GBoundaryQuadricWeight = 1e3;
static constexpr double GAreaFloorRel = 1e-7;
static constexpr double GMinEdgeFloor = 1e-7;
static constexpr double GQualFloor = 0.01;
static constexpr double GFlipDot = 0.2;
static constexpr uint32 GMaxRetry = 2;
static constexpr double GRetryCostScale = 8.0;
static constexpr double GRetryCostEpsilon = 1e-18;
static constexpr int32 GMaxSweeps = 12;
static constexpr double GSliverStiffFactor = 1e4;
static constexpr int32 GSliverMaxPasses = 64;
static constexpr int32 GSliverCapMaxDeletes = 512;
static constexpr double GSliverDegenerateArea = 1e-16;
static constexpr int32 GCostParallelMin = 4096;
static constexpr int32 GFacesPerRegion = 50000;
static constexpr int32 GMaxRegions = 32;
static constexpr int32 GMortonBits = 10;
static constexpr double GMortonMax = 1023.0;
static constexpr int32 GWorkerGenShift = 24;
static constexpr double GBigCoord = 1e300;
static constexpr double GTinyExtent = 1e-30;

static double ElapsedSeconds()
{
	using namespace std::chrono;
	static const steady_clock::time_point Start = steady_clock::now();

	return duration<double>(steady_clock::now() - Start).count();
}

struct FHangingVert
{
	double TAlong = 0.0;
	int32 Vert = 0;

	bool operator<(const FHangingVert& Rhs) const
	{
		return TAlong < Rhs.TAlong || (!(Rhs.TAlong < TAlong) && Vert < Rhs.Vert);
	}
};

struct FReduceWeldKey
{
	double X = 0.0;
	double Y = 0.0;
	double Z = 0.0;
	int32 Vert = 0;

	bool operator<(const FReduceWeldKey& Rhs) const
	{
		if (X != Rhs.X)
		{
			return X < Rhs.X;
		}
		if (Y != Rhs.Y)
		{
			return Y < Rhs.Y;
		}
		if (Z != Rhs.Z)
		{
			return Z < Rhs.Z;
		}
		return Vert < Rhs.Vert;
	}
};

static void WeldVertices(JOULE::FWorkMesh& Mesh, int32& OutMerged, int32& OutDropped, int32& OutRefused)
{
	const int32 NumIn = Mesh.NumVertSlots();
	std::vector<int32> Rep(NumIn, -1);

	{
		const auto SamePos = [](const FReduceWeldKey& Lhs, const FReduceWeldKey& Rhs)
		{
			return Lhs.X == Rhs.X && Lhs.Y == Rhs.Y && Lhs.Z == Rhs.Z;
		};

		std::vector<FReduceWeldKey> ByPos(NumIn);
		double XMin = GBigCoord;
		double XMax = -GBigCoord;
		for (int32 i = 0; i < NumIn; i++)
		{
			const JOULE::Vec3& P = Mesh.Pos[i];
			ByPos[i] = {P.x(), P.y(), P.z(), i};
			XMin = std::min(XMin, P.x());
			XMax = std::max(XMax, P.x());
		}

		const double XScale = XMax > XMin ? static_cast<double>(JOULE::GBucketSortNumBuckets) / (XMax - XMin) : 0.0;
		JOULE::SortBucketed(ByPos, [XMin, XScale](const FReduceWeldKey& Key)
		{
			return std::min(JOULE::GBucketSortNumBuckets - 1, static_cast<int32>((Key.X - XMin) * XScale));
		});

		std::vector<int32> MemberIndex(NumIn, -1);
		int32 NumMembers = 0;
		for (size_t Run = 0; Run < ByPos.size();)
		{
			size_t End = Run + 1;
			while (End < ByPos.size() && SamePos(ByPos[End], ByPos[Run]))
			{
				End++;
			}

			if (End - Run > 1)
			{
				for (size_t i = Run; i < End; i++)
				{
					MemberIndex[ByPos[i].Vert] = NumMembers++;
				}
			}

			Run = End;
		}

		std::vector<int32> Parent(NumIn);
		for (int32 i = 0; i < NumIn; i++)
		{
			Parent[i] = i;
		}
		const auto Find = [&Parent](int32 X)
		{
			while (Parent[X] != X)
			{
				Parent[X] = Parent[Parent[X]];
				X = Parent[X];
			}
			return X;
		};

		std::vector<std::map<int32, int32>> Adj(NumMembers);
		if (NumMembers > 0)
		{
			const int32 NumFaces = Mesh.NumFaceSlots();
			for (int32 Face = 0; Face < NumFaces; Face++)
			{
				for (int32 k = 0; k < 3; k++)
				{
					const int32 A = Mesh.Corner(Face, k);
					const int32 B = Mesh.Corner(Face, (k + 1) % 3);
					if (MemberIndex[A] >= 0)
					{
						Adj[MemberIndex[A]][B]++;
					}
					if (MemberIndex[B] >= 0)
					{
						Adj[MemberIndex[B]][A]++;
					}
				}
			}
		}

		const auto TryMerge = [&Adj, &MemberIndex, &Parent, &OutMerged, &OutRefused](int32 Ra, int32 Rb)
		{
			std::map<int32, int32>* AdjA = &Adj[MemberIndex[Ra]];
			std::map<int32, int32>* AdjB = &Adj[MemberIndex[Rb]];
			if (AdjA->size() < AdjB->size())
			{
				std::swap(Ra, Rb);
				std::swap(AdjA, AdjB);
			}
			if (AdjB->count(Ra))
			{
				// Direct edge between the two: merging collapses a face
				OutRefused++;
				return false;
			}
			for (const auto& [Other, Count] : *AdjB)
			{
				const auto Found = AdjA->find(Other);
				if ((Found != AdjA->end() ? Found->second : 0) + Count > 2)
				{
					// Distinct sheets: the fused edge would carry more than two faces
					OutRefused++;
					return false;
				}
			}
			for (const auto& [Other, Count] : *AdjB)
			{
				(*AdjA)[Other] += Count;
				if (MemberIndex[Other] >= 0)
				{
					std::map<int32, int32>& Back = Adj[MemberIndex[Other]];
					Back[Ra] += Count;
					Back.erase(Rb);
				}
			}
			AdjB->clear();
			Parent[Rb] = Ra;
			OutMerged++;
			return true;
		};

		std::vector<int32> Groups;
		for (size_t Run = 0; Run < ByPos.size();)
		{
			size_t End = Run + 1;
			while (End < ByPos.size() && SamePos(ByPos[End], ByPos[Run]))
			{
				End++;
			}

			if (End - Run > 1)
			{
				Groups.clear();
				for (size_t i = Run; i < End; i++)
				{
					const int32 Rv = Find(ByPos[i].Vert);
					bool bPlaced = false;
					for (int32& Group : Groups)
					{
						if (Rv == Group || TryMerge(Group, Rv))
						{
							Group = Find(Group);
							bPlaced = true;
							break;
						}
					}
					if (!bPlaced)
					{
						Groups.push_back(Rv);
					}
				}
			}

			Run = End;
		}

		for (int32 i = 0; i < NumIn; i++)
		{
			Rep[i] = Find(i);
		}
	}

	// Rebuild faces through the merge map, dropping index-degenerate then duplicate faces
	const int32 NumInFaces = Mesh.NumFaceSlots();
	std::vector<std::array<int32, 3>> Kept;
	Kept.reserve(NumInFaces);

	for (int32 Face = 0; Face < NumInFaces; Face++)
	{
		const int32 A = Rep[Mesh.Corner(Face, 0)];
		const int32 B = Rep[Mesh.Corner(Face, 1)];
		const int32 C = Rep[Mesh.Corner(Face, 2)];
		if (A == B || B == C || A == C)
		{
			OutDropped++;
			continue;
		}

		Kept.push_back({A, B, C});
	}

	std::vector<int32> Order(Kept.size());
	for (size_t i = 0; i < Order.size(); i++)
	{
		Order[i] = static_cast<int32>(i);
	}

	std::vector<std::array<int32, 3>> SortedTri(Kept.size());
	for (size_t i = 0; i < Kept.size(); i++)
	{
		SortedTri[i] = Kept[i];
		std::sort(SortedTri[i].begin(), SortedTri[i].end());
	}

	std::sort(Order.begin(), Order.end(), [&SortedTri](int32 Lhs, int32 Rhs)
	{
		return SortedTri[Lhs] < SortedTri[Rhs];
	});

	std::vector<uint8> Drop(Kept.size(), 0);
	for (size_t i = 1; i < Order.size(); i++)
	{
		if (SortedTri[Order[i]] == SortedTri[Order[i - 1]])
		{
			Drop[Order[i]] = 1;
			OutDropped++;
		}
	}

	// Compact to the vertices that survive in at least one kept face
	std::vector<JOULE::Vec3> NewPos;
	std::vector<int32> NewTri;
	std::vector<int32> Remap(NumIn, -1);
	NewTri.reserve(Kept.size() * 3);

	for (size_t i = 0; i < Kept.size(); i++)
	{
		if (Drop[i])
		{
			continue;
		}

		for (int32 k = 0; k < 3; k++)
		{
			const int32 Vert = Kept[i][k];
			if (Remap[Vert] < 0)
			{
				Remap[Vert] = static_cast<int32>(NewPos.size());
				NewPos.push_back(Mesh.Pos[Vert]);
			}

			NewTri.push_back(Remap[Vert]);
		}
	}

	Mesh.Pos.swap(NewPos);
	Mesh.Tri.swap(NewTri);
	Mesh.FDead.assign(Mesh.Tri.size() / 3, 0);
	Mesh.InvalidateEdgePartners();
}

static void SplitNonManifoldFans(JOULE::FWorkMesh& Mesh, int32& OutSplits)
{
	const int32 NumFaces = Mesh.NumFaceSlots();
	const int32 NumVerts = Mesh.NumVertSlots();

	const std::vector<int32>& PartnerFace = Mesh.EdgePartners();
	const int32 SplitsBefore = OutSplits;

	std::vector<int32> Start(NumVerts + 1, 0);
	std::vector<int32> Incident(static_cast<size_t>(NumFaces) * 3);

	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		for (int32 k = 0; k < 3; k++)
		{
			Start[Mesh.Corner(Face, k) + 1]++;
		}
	}

	for (int32 Vert = 0; Vert < NumVerts; Vert++)
	{
		Start[Vert + 1] += Start[Vert];
	}

	{
		std::vector<int32> Cursor(Start.begin(), Start.end() - 1);
		for (int32 Face = 0; Face < NumFaces; Face++)
		{
			for (int32 k = 0; k < 3; k++)
			{
				Incident[Cursor[Mesh.Corner(Face, k)]++] = Face;
			}
		}
	}

	std::vector<int32> Parent;
	std::vector<int32> FanCopy;

	for (int32 Vert = 0; Vert < NumVerts; Vert++)
	{
		const int32 Degree = Start[Vert + 1] - Start[Vert];
		if (Degree < 2)
		{
			continue;
		}

		const int32* Faces = &Incident[Start[Vert]];
		Parent.assign(Degree, 0);
		for (int32 i = 0; i < Degree; i++)
		{
			Parent[i] = i;
		}

		const auto Find = [&Parent](int32 Idx)
		{
			while (Parent[Idx] != Idx)
			{
				Parent[Idx] = Parent[Parent[Idx]];
				Idx = Parent[Idx];
			}

			return Idx;
		};

		for (int32 i = 0; i < Degree; i++)
		{
			const int32 Face = Faces[i];
			for (int32 k = 0; k < 3; k++)
			{
				if (Mesh.Corner(Face, k) != Vert && Mesh.Corner(Face, (k + 1) % 3) != Vert)
				{
					continue;
				}

				const int32 Partner = PartnerFace[3 * Face + k];
				if (Partner < 0)
				{
					continue;
				}

				for (int32 j = 0; j < Degree; j++)
				{
					if (Faces[j] != Partner)
					{
						continue;
					}

					const int32 RootA = Find(i);
					const int32 RootB = Find(j);
					if (RootA != RootB)
					{
						Parent[RootA] = RootB;
					}

					break;
				}
			}
		}

		// One root => already manifold here; every fan beyond the first gets its own copy
		FanCopy.assign(Degree, -1);
		const int32 FirstRoot = Find(0);

		for (int32 i = 0; i < Degree; i++)
		{
			const int32 Root = Find(i);
			if (Root == FirstRoot)
			{
				continue;
			}

			if (FanCopy[Root] < 0)
			{
				FanCopy[Root] = Mesh.NumVertSlots();
				Mesh.Pos.push_back(Mesh.Pos[Vert]);
				OutSplits++;
			}

			const int32 Face = Faces[i];
			for (int32 k = 0; k < 3; k++)
			{
				if (Mesh.Tri[3 * Face + k] == Vert)
				{
					Mesh.Tri[3 * Face + k] = FanCopy[Root];
				}
			}
		}
	}

	if (OutSplits > SplitsBefore)
	{
		Mesh.InvalidateEdgePartners();
	}
}

static void OrientFaces(JOULE::FWorkMesh& Mesh, int32& OutFlipped)
{
	const int32 NumFaces = Mesh.NumFaceSlots();

	const std::vector<int32>& Neighbour = Mesh.EdgePartners();

	std::vector<int8> Sign(NumFaces, 0);
	std::vector<int32> Root(NumFaces, 0);
	std::vector<int32> Stack;

	for (int32 Seed = 0; Seed < NumFaces; Seed++)
	{
		if (Sign[Seed] != 0)
		{
			continue;
		}

		Sign[Seed] = 1;
		Root[Seed] = Seed;
		Stack.assign(1, Seed);

		while (!Stack.empty())
		{
			const int32 Face = Stack.back();
			Stack.pop_back();

			for (int32 k = 0; k < 3; k++)
			{
				const int32 Next = Neighbour[3 * Face + k];
				if (Next < 0 || Sign[Next] != 0)
				{
					continue;
				}

				// Two faces that traverse the shared edge in the SAME direction disagree on winding
				const int32 From = Mesh.Corner(Face, k);
				bool bSameDirection = false;
				for (int32 j = 0; j < 3; j++)
				{
					bSameDirection = bSameDirection
						|| (Mesh.Corner(Next, j) == From && Neighbour[3 * Next + j] == Face);
				}

				Sign[Next] = bSameDirection ? static_cast<int8>(-Sign[Face]) : Sign[Face];
				Root[Next] = Seed;
				Stack.push_back(Next);
			}
		}
	}

	// The seed's own winding is arbitrary, so flip whichever side of each component is in the
	// minority -- a consistent sheet that also leaves a already-consistent input untouched
	std::vector<int32> Vote(NumFaces, 0);
	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		Vote[Root[Face]] += Sign[Face];
	}

	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		if (Sign[Face] * (Vote[Root[Face]] >= 0 ? 1 : -1) >= 0)
		{
			continue;
		}

		std::swap(Mesh.Tri[3 * Face + 1], Mesh.Tri[3 * Face + 2]);
		Mesh.SwapPartnersForFlip(Face);
		OutFlipped++;
	}
}

static int32 CloseHairlineCracks(JOULE::FWorkMesh& Mesh, double Tol)
{
	const int32 NumFaces = Mesh.NumFaceSlots();
	std::vector<int32> Parent(Mesh.NumVertSlots());
	for (size_t i = 0; i < Parent.size(); i++)
	{
		Parent[i] = static_cast<int32>(i);
	}

	const auto Find = [&Parent](int32 X)
	{
		while (Parent[X] != X)
		{
			Parent[X] = Parent[Parent[X]];
			X = Parent[X];
		}

		return X;
	};

	const double Tol2 = Tol * Tol;
	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		for (int32 k = 0; k < 3; k++)
		{
			const int32 A = Mesh.Corner(Face, k);
			const int32 B = Mesh.Corner(Face, (k + 1) % 3);
			if ((Mesh.Pos[A] - Mesh.Pos[B]).squaredNorm() >= Tol2)
			{
				continue;
			}

			const int32 RootA = Find(A);
			const int32 RootB = Find(B);
			if (RootA != RootB)
			{
				Parent[RootA] = RootB;
			}
		}
	}

	int32 NumMerged = 0;
	for (size_t i = 0; i < Parent.size(); i++)
	{
		if (Find(static_cast<int32>(i)) != static_cast<int32>(i))
		{
			NumMerged++;
		}
	}

	if (NumMerged == 0)
	{
		return 0;
	}

	std::vector<int32> NewTri;
	NewTri.reserve(Mesh.Tri.size());
	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		const int32 A = Find(Mesh.Corner(Face, 0));
		const int32 B = Find(Mesh.Corner(Face, 1));
		const int32 C = Find(Mesh.Corner(Face, 2));
		if (A == B || B == C || A == C)
		{
			continue;
		}

		NewTri.push_back(A);
		NewTri.push_back(B);
		NewTri.push_back(C);
	}

	Mesh.Tri.swap(NewTri);
	Mesh.FDead.assign(Mesh.Tri.size() / 3, 0);
	Mesh.InvalidateEdgePartners();

	return NumMerged;
}

static int32 SplitTJunctions(JOULE::FWorkMesh& Mesh, double Tol, int32& OutNewFaces)
{
	const int32 NumFaces = Mesh.NumFaceSlots();

	// Boundary edges and the single face behind each
	const std::vector<int32>& Partner = Mesh.EdgePartners();

	std::vector<int32> BoundarySlot;
	std::vector<int32> BoundaryVert;
	std::vector<uint8> IsBoundary(Mesh.NumVertSlots(), 0);

	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		for (int32 k = 0; k < 3; k++)
		{
			if (Partner[3 * Face + k] != JOULE::GBoundarySlot)
			{
				continue;
			}

			BoundarySlot.push_back(3 * Face + k);
			for (int32 Vert : {Mesh.Corner(Face, k), Mesh.Corner(Face, (k + 1) % 3)})
			{
				if (!IsBoundary[Vert])
				{
					IsBoundary[Vert] = 1;
					BoundaryVert.push_back(Vert);
				}
			}
		}
	}

	if (BoundarySlot.empty())
	{
		return 0;
	}

	// Hash grid over boundary verts, cells wide enough that walking an edge in cell strides and
	// testing the 27-neighbourhood covers a tube of radius >= Tol
	const double Cell = GTJuncCellRel * Tol;
	JOULE::FLinearMap Head;
	Head.Init(BoundaryVert.size() * 2 + 8);
	std::vector<int32> Next(BoundaryVert.size(), -1);

	const auto CellOf = [Cell](const JOULE::Vec3& Point)
	{
		return JOULE::FEnvelopeGrid::CellKey(static_cast<int64>(std::floor(Point.x() / Cell)),
			static_cast<int64>(std::floor(Point.y() / Cell)),
			static_cast<int64>(std::floor(Point.z() / Cell)));
	};

	for (size_t i = 0; i < BoundaryVert.size(); i++)
	{
		const uint64 Key = CellOf(Mesh.Pos[BoundaryVert[i]]);
		Next[i] = Head.Get(Key);
		Head.Set(Key, static_cast<int32>(i));
	}

	double MeanArea = 0.0;
	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		MeanArea += Mesh.FaceArea(Face);
	}
	MeanArea /= static_cast<double>(NumFaces);

	const double AreaFloor = GRepairAreaFloorRel * MeanArea;
	const double SegMin = Tol * GTJuncSegMinRel;

	std::vector<uint8> Consumed(NumFaces, 0);
	std::vector<int32> Extra;
	std::vector<FHangingVert> Hang;
	std::vector<uint8> Seen(Mesh.NumVertSlots(), 0);
	int32 NumSplit = 0;

	for (int32 Slot : BoundarySlot)
	{
		const int32 Face = Slot / 3;
		const int32 k = Slot % 3;
		if (Consumed[Face])
		{
			continue;
		}

		const int32 U = Mesh.Corner(Face, k);
		const int32 W = Mesh.Corner(Face, (k + 1) % 3);
		const int32 Apex = Mesh.Corner(Face, (k + 2) % 3);
		const JOULE::Vec3 Pu = Mesh.Pos[U];
		const JOULE::Vec3 Pw = Mesh.Pos[W];
		const JOULE::Vec3 Dir = Pw - Pu;
		const double LenSq = Dir.squaredNorm();
		if (LenSq <= 0.0)
		{
			continue;
		}

		// Walk the edge in cell strides so every point of it sees its own 27-neighbourhood
		Hang.clear();
		const double Len = std::sqrt(LenSq);
		const int32 NumSteps = std::max(1, static_cast<int32>(std::ceil(Len / Cell)));

		for (int32 Step = 0; Step <= NumSteps; Step++)
		{
			const JOULE::Vec3 Probe = Pu + Dir * (static_cast<double>(Step) / NumSteps); //-V609 
			const int64 Bx = static_cast<int64>(std::floor(Probe.x() / Cell));
			const int64 By = static_cast<int64>(std::floor(Probe.y() / Cell));
			const int64 Bz = static_cast<int64>(std::floor(Probe.z() / Cell));

			for (int64 Dz = -1; Dz <= 1; Dz++)
			{
				for (int64 Dy = -1; Dy <= 1; Dy++)
				{
					for (int64 Dx = -1; Dx <= 1; Dx++)
					{
						for (int32 Item = Head.Get(JOULE::FEnvelopeGrid::CellKey(Bx + Dx, By + Dy, Bz + Dz));
							Item >= 0; Item = Next[Item])
						{
							const int32 Vert = BoundaryVert[Item];
							if (Vert == U || Vert == W || Vert == Apex || Seen[Vert])
							{
								continue;
							}

							const double T = (Mesh.Pos[Vert] - Pu).dot(Dir) / LenSq;
							if (T <= 0.0 || T >= 1.0 || (Mesh.Pos[Vert] - (Pu + Dir * T)).norm() > Tol)
							{
								continue;
							}

							Seen[Vert] = 1;
							Hang.push_back({T, Vert});
						}
					}
				}
			}
		}

		for (const FHangingVert& Entry : Hang)
		{
			Seen[Entry.Vert] = 0;
		}

		if (Hang.empty())
		{
			continue;
		}

		std::sort(Hang.begin(), Hang.end());

		// Refuse the whole split rather than emit a sliver or a coincident-vertex triangle
		std::vector<int32> Chain;
		Chain.reserve(Hang.size() + 2);
		Chain.push_back(U);
		for (const FHangingVert& Entry : Hang)
		{
			Chain.push_back(Entry.Vert);
		}
		Chain.push_back(W);

		bool bOk = true;
		for (size_t i = 0; i + 1 < Chain.size() && bOk; i++)
		{
			const JOULE::Vec3& A = Mesh.Pos[Chain[i]];
			const JOULE::Vec3& B = Mesh.Pos[Chain[i + 1]];
			bOk = (B - A).norm() >= SegMin && JOULE::Geometry::TriArea3(A, B, Mesh.Pos[Apex]) >= AreaFloor;
		}

		if (!bOk)
		{
			continue;
		}

		for (size_t i = 0; i + 1 < Chain.size(); i++)
		{
			Extra.push_back(Chain[i]);
			Extra.push_back(Chain[i + 1]);
			Extra.push_back(Apex);
		}

		Consumed[Face] = 1;
		NumSplit++;
	}

	if (NumSplit == 0)
	{
		return 0;
	}

	std::vector<int32> NewTri;
	NewTri.reserve(Mesh.Tri.size() + Extra.size());
	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		if (Consumed[Face])
		{
			continue;
		}

		for (int32 k = 0; k < 3; k++)
		{
			NewTri.push_back(Mesh.Corner(Face, k));
		}
	}

	NewTri.insert(NewTri.end(), Extra.begin(), Extra.end());
	OutNewFaces += static_cast<int32>(NewTri.size() / 3) - NumFaces;

	Mesh.Tri.swap(NewTri);
	Mesh.FDead.assign(Mesh.Tri.size() / 3, 0);
	Mesh.InvalidateEdgePartners();

	return NumSplit;
}

static int32 FillSmallLoops(JOULE::FWorkMesh& Mesh, double Diag, int32& OutFaces)
{
	const int32 NumFaces = Mesh.NumFaceSlots();
	const int32 NumVerts = Mesh.NumVertSlots();

	// Boundary edges, kept in the direction the HOLE sees them: the incident face traverses u -> w,
	// so the missing surface runs w -> u, and chaining those gives a correctly wound ring
	const std::vector<int32>& Partner = Mesh.EdgePartners();

	std::vector<int32> NextOnLoop(NumVerts, -1);
	std::vector<int32> Degree(NumVerts, 0);
	double MeanArea = 0.0;
	int32 NumLive = 0;

	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		if (!Mesh.Alive(Face))
		{
			continue;
		}

		for (int32 k = 0; k < 3; k++)
		{
			if (Partner[3 * Face + k] != JOULE::GBoundarySlot)
			{
				continue;
			}

			const int32 From = Mesh.Corner(Face, (k + 1) % 3);
			const int32 To = Mesh.Corner(Face, k);
			NextOnLoop[From] = To;
			Degree[From]++;
			Degree[To]++;
		}
	}

	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		if (Mesh.Alive(Face))
		{
			MeanArea += Mesh.FaceArea(Face);
			NumLive++;
		}
	}

	if (NumLive == 0)
	{
		return 0;
	}

	MeanArea /= NumLive;
	const double AreaFloor = GRepairAreaFloorRel * MeanArea;
	const double ExtentCap = GFillExtentFrac * Diag;

	// Every chord an ear could cut runs between two boundary vertices, so only those edges can
	// collide with one. Indexing just them keeps this small on a multi-million-face input.
	int32 NumBoundary = 0;
	for (int32 Vert = 0; Vert < NumVerts; Vert++)
	{
		NumBoundary += Degree[Vert] > 0 ? 1 : 0;
	}

	JOULE::FLinearMap Chords;
	Chords.Init(static_cast<size_t>(NumBoundary) * 8 + 8);

	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		if (!Mesh.Alive(Face))
		{
			continue;
		}

		for (int32 k = 0; k < 3; k++)
		{
			const int32 A = Mesh.Corner(Face, k);
			const int32 B = Mesh.Corner(Face, (k + 1) % 3);
			if (Degree[A] > 0 && Degree[B] > 0)
			{
				Chords.Set(JOULE::PackUndirectedEdge(A, B), 1);
			}
		}
	}

	std::vector<uint8> Visited(NumVerts, 0);
	std::vector<int32> Ring;
	std::vector<int32> Extra;
	int32 NumFilled = 0;

	for (int32 Start = 0; Start < NumVerts; Start++)
	{
		if (NextOnLoop[Start] < 0 || Visited[Start])
		{
			continue;
		}

		// Trace the ring; a boundary vertex of degree != 2 is a pinch, so the loop is not a simple hole
		Ring.clear();
		bool bSimple = true;
		int32 Vert = Start;
		while (Vert >= 0 && !Visited[Vert])
		{
			Visited[Vert] = 1;
			Ring.push_back(Vert);
			bSimple = bSimple && Degree[Vert] == 2;
			Vert = NextOnLoop[Vert];
		}

		if (!bSimple || Vert != Start || static_cast<int32>(Ring.size()) < 3
			|| static_cast<int32>(Ring.size()) > GFillMaxEdges)
		{
			continue;
		}

		JOULE::Vec3 Lo = JOULE::Vec3::Constant(GBigCoord);
		JOULE::Vec3 Hi = JOULE::Vec3::Constant(-GBigCoord);
		JOULE::Vec3 Centroid = JOULE::Vec3::Zero();
		for (int32 Member : Ring)
		{
			Lo = Lo.cwiseMin(Mesh.Pos[Member]);
			Hi = Hi.cwiseMax(Mesh.Pos[Member]);
			Centroid += Mesh.Pos[Member];
		}

		Centroid /= static_cast<double>(Ring.size());

		if ((Hi - Lo).maxCoeff() > ExtentCap)
		{
			continue;
		}

		// Ring normal for the traced order, so the projection below is already counter-clockwise
		JOULE::Vec3 Normal = JOULE::Vec3::Zero();
		for (size_t i = 0; i < Ring.size(); i++)
		{
			Normal += (Mesh.Pos[Ring[i]] - Centroid).cross(Mesh.Pos[Ring[(i + 1) % Ring.size()]] - Centroid);
		}

		if (Normal.norm() < GTinyExtent)
		{
			continue;
		}

		Normal.normalize();

		// Flatness: out-of-plane spread against in-plane spread. A real chart border is not flat.
		double InPlane = 0.0;
		double OutOfPlane = 0.0;
		for (int32 Member : Ring)
		{
			const JOULE::Vec3 Delta = Mesh.Pos[Member] - Centroid;
			const double Along = Delta.dot(Normal);
			OutOfPlane = std::max(OutOfPlane, std::abs(Along));
			InPlane = std::max(InPlane, (Delta - Along * Normal).norm());
		}

		if (InPlane <= 0.0 || OutOfPlane / InPlane > GFillFlatMax)
		{
			continue;
		}

		JOULE::Vec3 Ex = std::abs(Normal.x()) < 0.9 ? JOULE::Vec3(1, 0, 0) : JOULE::Vec3(0, 1, 0);
		Ex = (Ex - Ex.dot(Normal) * Normal).normalized();
		const JOULE::Vec3 Ey = Normal.cross(Ex);

		std::vector<double> Px(Ring.size());
		std::vector<double> Py(Ring.size());
		for (size_t i = 0; i < Ring.size(); i++)
		{
			const JOULE::Vec3 Delta = Mesh.Pos[Ring[i]] - Centroid;
			Px[i] = Delta.dot(Ex);
			Py[i] = Delta.dot(Ey);
		}

		const auto Cross2 = [&Px, &Py](int32 A, int32 B, int32 C)
		{
			return (Px[B] - Px[A]) * (Py[C] - Py[A]) - (Px[C] - Px[A]) * (Py[B] - Py[A]);
		};

		std::vector<int32> Live(Ring.size());
		for (size_t i = 0; i < Ring.size(); i++)
		{
			Live[i] = static_cast<int32>(i);
		}

		std::vector<std::array<int32, 3>> Ears;
		bool bClipped = true;

		while (Live.size() > 3 && bClipped)
		{
			bClipped = false;
			const int32 Count = static_cast<int32>(Live.size());

			for (int32 k = 0; k < Count; k++)
			{
				const int32 A = Live[(k - 1 + Count) % Count];
				const int32 B = Live[k];
				const int32 C = Live[(k + 1) % Count];
				if (Cross2(A, B, C) <= 0.0
					|| JOULE::Geometry::TriArea3(Mesh.Pos[Ring[A]], Mesh.Pos[Ring[B]], Mesh.Pos[Ring[C]]) < AreaFloor
					|| Chords.Get(JOULE::PackUndirectedEdge(Ring[A], Ring[C])) > 0)
				{
					continue;
				}

				bool bClear = true;
				for (int32 j = 0; j < Count && bClear; j++)
				{
					const int32 Probe = Live[j];
					if (Probe == A || Probe == B || Probe == C)
					{
						continue;
					}

					bClear = Cross2(A, B, Probe) < 0.0 || Cross2(B, C, Probe) < 0.0 || Cross2(C, A, Probe) < 0.0;
				}

				if (!bClear)
				{
					continue;
				}

				Ears.push_back({Ring[A], Ring[B], Ring[C]});
				Chords.Set(JOULE::PackUndirectedEdge(Ring[A], Ring[C]), 1);
				Live.erase(Live.begin() + k);
				bClipped = true;
				break;
			}
		}

		if (Live.size() != 3 || !bClipped)
		{
			continue;
		}

		Ears.push_back({Ring[Live[0]], Ring[Live[1]], Ring[Live[2]]});

		for (const std::array<int32, 3>& Ear : Ears)
		{
			Extra.push_back(Ear[0]);
			Extra.push_back(Ear[1]);
			Extra.push_back(Ear[2]);
		}

		NumFilled++;
	}

	if (NumFilled == 0)
	{
		return 0;
	}

	Mesh.Tri.insert(Mesh.Tri.end(), Extra.begin(), Extra.end());
	Mesh.FDead.assign(Mesh.Tri.size() / 3, 0);
	Mesh.InvalidateEdgePartners();
	OutFaces += static_cast<int32>(Extra.size() / 3);

	return NumFilled;
}

static void BuildQuadrics(const JOULE::FWorkMesh& Mesh, double MeanEdge, std::vector<JOULE::FQuadric>& Out)
{
	const int32 NumFaces = Mesh.NumFaceSlots();
	const double Sn2 = GSigmaN * GSigmaN;
	const double Sp2 = (GSigmaPRel * MeanEdge) * (GSigmaPRel * MeanEdge);

	Out.assign(Mesh.NumVertSlots(), JOULE::FQuadric());

	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		if (!Mesh.Alive(Face) || Mesh.FaceArea(Face) <= 0.0)
		{
			continue;
		}

		const JOULE::Vec3 Centroid = (Mesh.CornerPos(Face, 0) + Mesh.CornerPos(Face, 1) + Mesh.CornerPos(Face, 2)) / 3.0;
		const JOULE::FQuadric Q = JOULE::ProbPlaneQuadric(JOULE::SafeNormal(Mesh.FaceNormal(Face)), Centroid, Sn2, Sp2,
			Mesh.FaceArea(Face));

		for (int32 k = 0; k < 3; k++)
		{
			Out[Mesh.Corner(Face, k)].Add(Q);
		}
	}

	// A heavy plane through each boundary edge, perpendicular to its face, pins chart outlines in the
	// cost ORDER; what actually bounds their simplification is the envelope
	const std::vector<int32>& Partner = Mesh.EdgePartners();

	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		if (!Mesh.Alive(Face))
		{
			continue;
		}

		for (int32 k = 0; k < 3; k++)
		{
			if (Partner[3 * Face + k] != JOULE::GBoundarySlot)
			{
				continue;
			}

			const int32 Va = std::min(Mesh.Corner(Face, k), Mesh.Corner(Face, (k + 1) % 3));
			const int32 Vb = std::max(Mesh.Corner(Face, k), Mesh.Corner(Face, (k + 1) % 3));
			const JOULE::Vec3 Edge = Mesh.Pos[Vb] - Mesh.Pos[Va];
			const double Length = Edge.norm();
			const JOULE::Vec3 Perp = JOULE::SafeNormal(Edge.cross(JOULE::SafeNormal(Mesh.FaceNormal(Face))));

			if (Length > 0.0 && Perp.squaredNorm() > 0.5)
			{
				const JOULE::Vec3 Mid = (Mesh.Pos[Va] + Mesh.Pos[Vb]) * 0.5;
				const JOULE::FQuadric Q = JOULE::ProbPlaneQuadric(Perp, Mid, Sn2, Sp2,
					GBoundaryQuadricWeight * Length * Length);
				Out[Va].Add(Q);
				Out[Vb].Add(Q);
			}
		}
	}
}

static int64 DrainHeap(JOULE::FCollapseEngine& Engine, std::vector<JOULE::FHeapEntry>& Heap, std::vector<int32>* Dirty, int32 Stamp)
{
	const JOULE::FHeapCompare Compare;
	JOULE::FWorkMesh& Mesh = Engine.Mesh;
	int64 NumCollapses = 0;

	while (!Heap.empty())
	{
		std::pop_heap(Heap.begin(), Heap.end(), Compare);
		JOULE::FHeapEntry Entry = Heap.back();
		Heap.pop_back();

		if (!Mesh.VAlive[Entry.A] || !Mesh.VAlive[Entry.B]
			|| Mesh.Version[Entry.A] != Entry.VerA || Mesh.Version[Entry.B] != Entry.VerB)
		{
			continue;
		}

		const bool bFutileRetry = Entry.Retry > 0 && Entry.CollapsesAtPush == static_cast<uint32>(NumCollapses);

		const int32 Result = bFutileRetry ? -1 : Engine.TryCollapse(Entry.A, Entry.B);

		if (Result < 0)
		{
			// A refused edge gets a couple of penalized retries: its neighbourhood may free up later
			if (Entry.Retry < GMaxRetry && Mesh.VAlive[Entry.A] && Mesh.VAlive[Entry.B])
			{
				Entry.Cost = Entry.Cost * GRetryCostScale + GRetryCostEpsilon;
				Entry.Retry++;
				Entry.VerA = Mesh.Version[Entry.A];
				Entry.VerB = Mesh.Version[Entry.B];
				Entry.CollapsesAtPush = static_cast<uint32>(NumCollapses);
				Heap.push_back(Entry);
				std::push_heap(Heap.begin(), Heap.end(), Compare);
			}

			continue;
		}

		NumCollapses++;

		const int32 Keep = Entry.A;
		Engine.CurGen++;
		Engine.Ring.clear();

		for (int32 Face : Mesh.VF[Keep].Faces)
		{
			for (int32 k = 0; k < 3; k++)
			{
				if (Mesh.Corner(Face, k) != Keep)
				{
					Engine.Touch(Mesh.Corner(Face, k));
				}
			}
		}

		for (int32 Nbr : Engine.Ring)
		{
			if (!Mesh.VAlive[Nbr])
			{
				continue;
			}

			JOULE::FHeapEntry Fresh;
			Fresh.Cost = Engine.EdgeCost(Keep, Nbr);
			Fresh.A = Keep;
			Fresh.B = Nbr;
			Fresh.VerA = Mesh.Version[Keep];
			Fresh.VerB = Mesh.Version[Nbr];
			Fresh.Retry = 0;
			Fresh.CollapsesAtPush = 0;

			Heap.push_back(Fresh);
			std::push_heap(Heap.begin(), Heap.end(), Compare);
		}

		if (Dirty)
		{
			(*Dirty)[Keep] = Stamp;
			for (int32 Nbr : Engine.Ring)
			{
				(*Dirty)[Nbr] = Stamp;
			}
		}
	}

	return NumCollapses;
}

struct FMortonFace
{
	uint64 Code = 0;
	int32 Face = 0;

	bool operator<(const FMortonFace& Rhs) const
	{
		return Code < Rhs.Code || (!(Rhs.Code < Code) && Face < Rhs.Face);
	}
};

struct FDecimateRegion
{
	/** The faces this region owns */
	std::vector<int32> Faces;

	/**
	 * This region's SHARE of the global voxel centroid counts, seeded from its own faces. The
	 * occupancy guard never lets a share reach zero where it started positive, and the global count
	 * is the sum of the shares, so no originally-occupied voxel can lose its last centroid either.
	 */
	std::vector<int32> VoxShare;

	/** This region's share of the per-component live-face budget, checked the same way */
	std::vector<int32> CompBudget;

	/** Collapses this region committed */
	int64 Collapses = 0;
};

static uint64 MortonCode(uint32 X, uint32 Y, uint32 Z)
{
	uint64 Code = 0;
	for (int32 Bit = 0; Bit < GMortonBits; Bit++)
	{
		Code |= static_cast<uint64>((X >> Bit) & 1u) << (3 * Bit);
		Code |= static_cast<uint64>((Y >> Bit) & 1u) << (3 * Bit + 1);
		Code |= static_cast<uint64>((Z >> Bit) & 1u) << (3 * Bit + 2);
	}

	return Code;
}

static int64 DecimateRegions(JOULE::FWorkMesh& Mesh, const JOULE::FCollapseRules& Rules, int32 NumRegions, bool bVerbose, double RunStart)
{
	const int32 NumFaceSlots = Mesh.NumFaceSlots();
	const bool bVoxel = Rules.Voxel && Rules.Voxel->CrossSection > 0.0;

	JOULE::Vec3 Lo = JOULE::Vec3::Constant(GBigCoord);
	JOULE::Vec3 Hi = JOULE::Vec3::Constant(-GBigCoord);
	for (int32 Face = 0; Face < NumFaceSlots; Face++)
	{
		if (!Mesh.Alive(Face))
		{
			continue;
		}

		const JOULE::Vec3 Centroid = (Mesh.CornerPos(Face, 0) + Mesh.CornerPos(Face, 1) + Mesh.CornerPos(Face, 2)) / 3.0;
		Lo = Lo.cwiseMin(Centroid);
		Hi = Hi.cwiseMax(Centroid);
	}

	const JOULE::Vec3 Extent = (Hi - Lo).cwiseMax(JOULE::Vec3::Constant(GTinyExtent));
	std::vector<FMortonFace> Ordered;
	Ordered.reserve(NumFaceSlots);

	for (int32 Face = 0; Face < NumFaceSlots; Face++)
	{
		if (!Mesh.Alive(Face))
		{
			continue;
		}

		const JOULE::Vec3 Centroid = (Mesh.CornerPos(Face, 0) + Mesh.CornerPos(Face, 1) + Mesh.CornerPos(Face, 2)) / 3.0;
		const JOULE::Vec3 Unit = (Centroid - Lo).cwiseQuotient(Extent) * GMortonMax;
		Ordered.push_back({MortonCode(static_cast<uint32>(Unit.x()), static_cast<uint32>(Unit.y()),
			static_cast<uint32>(Unit.z())), Face});
	}

	std::sort(Ordered.begin(), Ordered.end());

	std::vector<FDecimateRegion> Regions(NumRegions);
	for (size_t i = 0; i < Ordered.size(); i++)
	{
		Regions[std::min<size_t>(NumRegions - 1, i * NumRegions / Ordered.size())].Faces.push_back(Ordered[i].Face);
	}

	// A vertex two regions can both reach is frontier: neither may touch its neighbourhood
	std::vector<int32> Owner(Mesh.NumVertSlots(), -1);
	std::vector<uint8> Frontier(Mesh.NumVertSlots(), 0);

	for (int32 Region = 0; Region < NumRegions; Region++)
	{
		for (int32 Face : Regions[Region].Faces)
		{
			for (int32 k = 0; k < 3; k++)
			{
				const int32 Vert = Mesh.Corner(Face, k);
				if (Owner[Vert] < 0)
				{
					Owner[Vert] = Region;
				}
				else if (Owner[Vert] != Region)
				{
					Frontier[Vert] = 1;
				}
			}
		}
	}

	for (int32 Region = 0; Region < NumRegions; Region++)
	{
		FDecimateRegion& Share = Regions[Region];
		Share.CompBudget.assign(Mesh.ComponentFaces.size(), 0);
		if (bVoxel)
		{
			Share.VoxShare.assign(Rules.Voxel->Count.size(), 0);
		}

		for (int32 Face : Share.Faces)
		{
			Share.CompBudget[Mesh.Component[Mesh.Corner(Face, 0)]]++;
			if (bVoxel)
			{
				Share.VoxShare[Rules.Voxel->FaceVoxel[Face]]++;
			}
		}
	}

	ParallelFor(NumRegions, [&](int32 Region)
	{
		FDecimateRegion& Share = Regions[Region];
		JOULE::FCollapseEngine Engine(Mesh, Rules, (Region + 1) << GWorkerGenShift);
		Engine.Region = Region;
		Engine.FrontierVert = &Frontier;
		Engine.CompFaces = &Share.CompBudget;
		if (bVoxel)
		{
			Engine.VoxCount = &Share.VoxShare;
		}

		std::vector<uint64> EdgeKeys;
		for (int32 Face : Share.Faces)
		{
			for (int32 k = 0; k < 3; k++)
			{
				const int32 A = Mesh.Corner(Face, k);
				const int32 B = Mesh.Corner(Face, (k + 1) % 3);
				if (!Frontier[A] && !Frontier[B])
				{
					EdgeKeys.push_back(JOULE::PackUndirectedEdge(A, B));
				}
			}
		}

		std::sort(EdgeKeys.begin(), EdgeKeys.end());
		EdgeKeys.erase(std::unique(EdgeKeys.begin(), EdgeKeys.end()), EdgeKeys.end());

		std::vector<JOULE::FHeapEntry> Heap(EdgeKeys.size());
		for (size_t i = 0; i < EdgeKeys.size(); i++)
		{
			JOULE::FHeapEntry& Entry = Heap[i];
			Entry.A = JOULE::UnpackEdgeLo(EdgeKeys[i]);
			Entry.B = JOULE::UnpackEdgeHi(EdgeKeys[i]);
			Entry.VerA = Mesh.Version[Entry.A];
			Entry.VerB = Mesh.Version[Entry.B];
			Entry.Retry = 0;
			Entry.CollapsesAtPush = 0;
			Entry.Cost = Engine.EdgeCost(Entry.A, Entry.B);
		}

		std::make_heap(Heap.begin(), Heap.end(), JOULE::FHeapCompare());
		Share.Collapses = DrainHeap(Engine, Heap, nullptr, 0);
	});

	// Rebuild the global ledgers from the surviving faces: they are the sum of the shares, but the
	// shares were only ever decremented locally
	std::fill(Mesh.ComponentFaces.begin(), Mesh.ComponentFaces.end(), 0);
	if (bVoxel)
	{
		std::fill(Rules.Voxel->Count.begin(), Rules.Voxel->Count.end(), 0);
	}

	int64 NumCollapses = 0;
	for (const FDecimateRegion& Share : Regions)
	{
		NumCollapses += Share.Collapses;
	}

	int32 LiveFaces = 0;
	for (int32 Face = 0; Face < NumFaceSlots; Face++)
	{
		if (!Mesh.Alive(Face))
		{
			continue;
		}

		Mesh.ComponentFaces[Mesh.Component[Mesh.Corner(Face, 0)]]++;
		if (bVoxel)
		{
			Rules.Voxel->Count[Rules.Voxel->FaceVoxel[Face]]++;
		}

		LiveFaces++;
	}

	if (bVerbose)
	{
		JOULE_LOG(Display, Reduce, "Regions: %d x %zu faces, +%lld collapses -> %d faces (%.2fs)",
			NumRegions, Ordered.size() / NumRegions, static_cast<long long>(NumCollapses), LiveFaces,
			ElapsedSeconds() - RunStart);
	}

	return NumCollapses;
}

static int64 Decimate(JOULE::FCollapseEngine& Engine, bool bVerbose, double RunStart)
{
	JOULE::FWorkMesh& Mesh = Engine.Mesh;
	std::vector<int32> Dirty(Mesh.NumVertSlots(), 0);
	std::vector<uint8> Near;
	std::vector<JOULE::FHeapEntry> Heap;
	std::vector<uint64> EdgeKeys;
	int64 NumCollapses = 0;

	// Region-parallel first: on a large input this is where nearly every collapse happens, and the
	// serial sweeps below only have the region seams left to do
	int32 LiveFaces = 0;
	for (int32 Face = 0; Face < Mesh.NumFaceSlots(); Face++)
	{
		LiveFaces += Mesh.Alive(Face) ? 1 : 0;
	}

	const int32 NumRegions = std::min(GMaxRegions, LiveFaces / GFacesPerRegion);
	if (NumRegions >= 2)
	{
		NumCollapses += DecimateRegions(Mesh, Engine.Rules, NumRegions, bVerbose, RunStart);
	}

	for (int32 Sweep = 0; Sweep < GMaxSweeps; Sweep++)
	{
		const bool bGated = Sweep > 0;
		if (bGated)
		{
			// Eligible for a re-test: everything the previous sweep stamped, plus one ring around it
			Near.assign(Mesh.NumVertSlots(), 0);
			for (int32 Vert = 0; Vert < Mesh.NumVertSlots(); Vert++)
			{
				if (Dirty[Vert] != Sweep)
				{
					continue;
				}

				Near[Vert] = 1;
				for (int32 Face : Mesh.VF[Vert].Faces)
				{
					if (!Mesh.Alive(Face))
					{
						continue;
					}

					for (int32 k = 0; k < 3; k++)
					{
						Near[Mesh.Corner(Face, k)] = 1;
					}
				}
			}
		}

		EdgeKeys.clear();
		for (int32 Face = 0; Face < Mesh.NumFaceSlots(); Face++)
		{
			if (!Mesh.Alive(Face))
			{
				continue;
			}

			for (int32 k = 0; k < 3; k++)
			{
				const int32 A = Mesh.Corner(Face, k);
				const int32 B = Mesh.Corner(Face, (k + 1) % 3);
				if (!bGated || Near[A] || Near[B])
				{
					EdgeKeys.push_back(JOULE::PackUndirectedEdge(A, B));
				}
			}
		}

		const int32 NumVerts = Mesh.NumVertSlots();
		JOULE::SortBucketed(EdgeKeys, [NumVerts](uint64 Key) { return JOULE::EdgeKeyBucket(Key, NumVerts); });
		EdgeKeys.erase(std::unique(EdgeKeys.begin(), EdgeKeys.end()), EdgeKeys.end());

		// Pricing is a read-only quadric solve per edge, so the fill is per-slot and order-free
		Heap.resize(EdgeKeys.size());
		const auto PriceEdge = [&](int32 i)
		{
			JOULE::FHeapEntry& Entry = Heap[i];
			Entry.A = JOULE::UnpackEdgeLo(EdgeKeys[i]);
			Entry.B = JOULE::UnpackEdgeHi(EdgeKeys[i]);
			Entry.VerA = Mesh.Version[Entry.A];
			Entry.VerB = Mesh.Version[Entry.B];
			Entry.Retry = 0;
			Entry.CollapsesAtPush = 0;
		};

		for (int32 i = 0; i < static_cast<int32>(EdgeKeys.size()); i++)
		{
			PriceEdge(i);
		}

		if (static_cast<int32>(EdgeKeys.size()) >= GCostParallelMin)
		{
			ParallelFor(static_cast<int32>(EdgeKeys.size()), [&](int32 i)
			{
				Heap[i].Cost = Engine.EdgeCost(Heap[i].A, Heap[i].B);
			});
		}
		else
		{
			for (int32 i = 0; i < static_cast<int32>(EdgeKeys.size()); i++)
			{
				Heap[i].Cost = Engine.EdgeCost(Heap[i].A, Heap[i].B);
			}
		}

		std::make_heap(Heap.begin(), Heap.end(), JOULE::FHeapCompare());

		const int64 Before = NumCollapses;
		NumCollapses += DrainHeap(Engine, Heap, &Dirty, Sweep + 1);

		if (bVerbose)
		{
			JOULE_LOG(Display, Reduce, "Sweep %d: +%lld collapses (%.2fs)",
				Sweep, static_cast<long long>(NumCollapses - Before), ElapsedSeconds() - RunStart);
		}

		if (NumCollapses == Before)
		{
			break;
		}
	}

	return NumCollapses;
}

static double TupleStiffness(const JOULE::FWorkMesh& Mesh, int32 A, int32 B, int32 C)
{
	const JOULE::Vec3& Pa = Mesh.Pos[A];
	const JOULE::Vec3& Pb = Mesh.Pos[B];
	const JOULE::Vec3& Pc = Mesh.Pos[C];
	const double Area = JOULE::Geometry::TriArea3(Pa, Pb, Pc);
	const double MaxEdgeSq = std::max((Pb - Pa).squaredNorm(),
		std::max((Pc - Pb).squaredNorm(), (Pa - Pc).squaredNorm()));

	return Area > 0.0 ? MaxEdgeSq / (Area * Area) : std::numeric_limits<double>::max();
}

static int32 OppositeFace(const JOULE::FWorkMesh& Mesh, int32 Face, int32 A, int32 B)
{
	int32 Found = -1;
	for (int32 Other : Mesh.VF[A].Faces)
	{
		if (Other == Face || !Mesh.Alive(Other))
		{
			continue;
		}

		if (Mesh.Corner(Other, 0) == B || Mesh.Corner(Other, 1) == B || Mesh.Corner(Other, 2) == B)
		{
			if (Found >= 0)
			{
				return -1;
			}

			Found = Other;
		}
	}

	return Found;
}

static bool EdgeExists(const JOULE::FWorkMesh& Mesh, int32 A, int32 B)
{
	for (int32 Face : Mesh.VF[A].Faces)
	{
		if (Mesh.Alive(Face)
			&& (Mesh.Corner(Face, 0) == B || Mesh.Corner(Face, 1) == B || Mesh.Corner(Face, 2) == B))
		{
			return true;
		}
	}

	return false;
}

static void ForgetFace(JOULE::FWorkMesh& Mesh, int32 Vert, int32 Face)
{
	std::vector<int32>& Incident = Mesh.VF[Vert].Faces;
	const std::vector<int32>::iterator It = std::find(Incident.begin(), Incident.end(), Face);
	if (It != Incident.end())
	{
		Incident.erase(It);
	}
}

static bool TryFlip(JOULE::FWorkMesh& Mesh, int32 Face)
{
	std::array<int32, 3> Order = {0, 1, 2};
	std::array<double, 3> EdgeSq;
	for (int32 k = 0; k < 3; k++)
	{
		EdgeSq[k] = (Mesh.CornerPos(Face, k) - Mesh.CornerPos(Face, (k + 1) % 3)).squaredNorm();
	}

	std::sort(Order.begin(), Order.end(), [&EdgeSq](int32 Lhs, int32 Rhs) { return EdgeSq[Lhs] > EdgeSq[Rhs]; });

	for (int32 k : Order)
	{
		const int32 U = Mesh.Corner(Face, k);
		const int32 W = Mesh.Corner(Face, (k + 1) % 3);
		const int32 A = Mesh.Corner(Face, (k + 2) % 3);
		const int32 Other = OppositeFace(Mesh, Face, U, W);
		if (Other < 0)
		{
			continue;
		}

		int32 B = -1;
		for (int32 j = 0; j < 3; j++)
		{
			if (Mesh.Corner(Other, j) != U && Mesh.Corner(Other, j) != W)
			{
				B = Mesh.Corner(Other, j);
			}
		}

		if (B < 0 || B == A || EdgeExists(Mesh, A, B))
		{
			continue;
		}

		// The quad reads U, B, W, A; swapping U-W for A-B gives (A, U, B) and (A, B, W)
		if (JOULE::Geometry::TriArea3(Mesh.Pos[A], Mesh.Pos[U], Mesh.Pos[B]) < GSliverDegenerateArea
			|| JOULE::Geometry::TriArea3(Mesh.Pos[A], Mesh.Pos[B], Mesh.Pos[W]) < GSliverDegenerateArea)
		{
			continue;
		}

		const JOULE::Vec3 Reference = Mesh.FaceNormal(Face);
		const JOULE::Vec3 N1 = (Mesh.Pos[U] - Mesh.Pos[A]).cross(Mesh.Pos[B] - Mesh.Pos[A]);
		const JOULE::Vec3 N2 = (Mesh.Pos[B] - Mesh.Pos[A]).cross(Mesh.Pos[W] - Mesh.Pos[A]);
		if (N1.dot(Reference) <= 0.0 || N2.dot(Reference) <= 0.0)
		{
			continue;
		}

		const double Was = std::max(Mesh.FaceStiffness(Face), Mesh.FaceStiffness(Other));
		const double Now = std::max(TupleStiffness(Mesh, A, U, B), TupleStiffness(Mesh, A, B, W));
		if (Now >= Was)
		{
			continue;
		}

		Mesh.Tri[3 * Face] = A;
		Mesh.Tri[3 * Face + 1] = U;
		Mesh.Tri[3 * Face + 2] = B;
		Mesh.Tri[3 * Other] = A;
		Mesh.Tri[3 * Other + 1] = B;
		Mesh.Tri[3 * Other + 2] = W;

		Mesh.VF[A].Faces.push_back(Other);
		Mesh.VF[B].Faces.push_back(Face);
		ForgetFace(Mesh, U, Other);
		ForgetFace(Mesh, W, Face);
		Mesh.InvalidateEdgePartners();

		return true;
	}

	return false;
}

struct FConditionCandidate
{
	/** 0 when both ends are corners of the ill face, 1 for a wider ring neighbour */
	int32 Tier = 0;

	/** Distance the dying vertex moves */
	double Length = 0.0;

	/** The vertex that survives and keeps its position */
	int32 Keep = -1;

	/** The vertex that dies */
	int32 Gone = -1;

	/** Face edges before ring edges, then shortest travel, then vertex id for a stable order */
	bool operator<(const FConditionCandidate& Rhs) const
	{
		if (Tier != Rhs.Tier)
		{
			return Tier < Rhs.Tier;
		}

		return Length < Rhs.Length || (Length == Rhs.Length && Keep < Rhs.Keep);
	}
};

static bool TryConditionCollapse(JOULE::FCollapseEngine& Engine, int32 Face)
{
	JOULE::FWorkMesh& Mesh = Engine.Mesh;
	const std::array<int32, 3> Own = {Mesh.Corner(Face, 0), Mesh.Corner(Face, 1), Mesh.Corner(Face, 2)};
	std::vector<FConditionCandidate> Candidates;

	for (int32 Gone : Own)
	{
		for (int32 Incident : Mesh.VF[Gone].Faces)
		{
			if (!Mesh.Alive(Incident))
			{
				continue;
			}

			for (int32 j = 0; j < 3; j++)
			{
				const int32 Keep = Mesh.Corner(Incident, j);
				if (Keep == Gone)
				{
					continue;
				}

				const bool bOwn = Keep == Own[0] || Keep == Own[1] || Keep == Own[2];
				Candidates.push_back({bOwn ? 0 : 1, (Mesh.Pos[Keep] - Mesh.Pos[Gone]).norm(), Keep, Gone});
			}
		}
	}

	std::sort(Candidates.begin(), Candidates.end());

	for (const FConditionCandidate& Candidate : Candidates)
	{
		if (Engine.TryCollapse(Candidate.Keep, Candidate.Gone) >= 0)
		{
			return true;
		}
	}

	return false;
}

static int32 ConditionSlivers(JOULE::FCollapseEngine& Engine)
{
	JOULE::FWorkMesh& Mesh = Engine.Mesh;

	std::vector<double> Stiff;
	Stiff.reserve(Mesh.NumFaceSlots());
	for (int32 Face = 0; Face < Mesh.NumFaceSlots(); Face++)
	{
		if (Mesh.Alive(Face))
		{
			Stiff.push_back(Mesh.FaceStiffness(Face));
		}
	}

	if (Stiff.empty())
	{
		return 0;
	}

	std::nth_element(Stiff.begin(), Stiff.begin() + Stiff.size() / 2, Stiff.end());
	const double Cap = Stiff[Stiff.size() / 2] * GSliverStiffFactor;

	if (!(Cap > 0.0))
	{
		return 0;
	}

	const auto IsIll = [&Mesh, Cap](int32 Face)
	{
		return Mesh.Alive(Face) && (Mesh.FaceArea(Face) <= 0.0 || Mesh.FaceStiffness(Face) > Cap);
	};

	int32 NumOps = 0;
	std::vector<int32> Ill;

	for (int32 Pass = 0; Pass < GSliverMaxPasses; Pass++)
	{
		Ill.clear();
		for (int32 Face = 0; Face < Mesh.NumFaceSlots(); Face++)
		{
			if (IsIll(Face))
			{
				Ill.push_back(Face);
			}
		}

		if (Ill.empty())
		{
			break;
		}

		std::sort(Ill.begin(), Ill.end(), [&Mesh](int32 Lhs, int32 Rhs)
		{
			return Mesh.FaceStiffness(Lhs) > Mesh.FaceStiffness(Rhs);
		});

		const int32 Before = NumOps;
		for (int32 Face : Ill)
		{
			if (IsIll(Face) && (TryConditionCollapse(Engine, Face) || TryFlip(Mesh, Face)))
			{
				NumOps++;
			}
		}

		if (NumOps == Before)
		{
			break;
		}
	}

	// What is left on a border is a boundary cap: deleting it recedes the boundary around its
	// opposite vertex, which folds nothing and cannot go non-manifold. It does drop surface, so under
	// an envelope it earns the same certificate a collapse does. Geometry is fixed from here, so count
	// the ill faces' edges once and decrement in place.
	Ill.clear();
	for (int32 Face = 0; Face < Mesh.NumFaceSlots(); Face++)
	{
		if (IsIll(Face))
		{
			Ill.push_back(Face);
		}
	}

	if (Ill.empty())
	{
		return NumOps;
	}

	std::unordered_map<uint64, int32> EdgeCount;
	EdgeCount.reserve(Ill.size() * 3);
	for (int32 Face : Ill)
	{
		for (int32 k = 0; k < 3; k++)
		{
			EdgeCount[JOULE::PackUndirectedEdge(Mesh.Corner(Face, k), Mesh.Corner(Face, (k + 1) % 3))] = 0;
		}
	}

	for (int32 Face = 0; Face < Mesh.NumFaceSlots(); Face++)
	{
		if (!Mesh.Alive(Face))
		{
			continue;
		}

		for (int32 k = 0; k < 3; k++)
		{
			const std::unordered_map<uint64, int32>::iterator It =
				EdgeCount.find(JOULE::PackUndirectedEdge(Mesh.Corner(Face, k), Mesh.Corner(Face, (k + 1) % 3)));
			if (It != EdgeCount.end())
			{
				It->second++;
			}
		}
	}

	std::vector<uint8> Refused(Ill.size(), 0);

	for (int32 Iter = 0; Iter < GSliverCapMaxDeletes; Iter++)
	{
		int32 Victim = -1;
		int32 VictimSlot = -1;
		double Worst = Cap;

		for (size_t Slot = 0; Slot < Ill.size(); Slot++)
		{
			const int32 Face = Ill[Slot];
			if (Refused[Slot] || !Mesh.Alive(Face) || Mesh.FaceStiffness(Face) <= Worst)
			{
				continue;
			}

			bool bOnBorder = false;
			for (int32 k = 0; k < 3; k++)
			{
				bOnBorder = bOnBorder
					|| EdgeCount[JOULE::PackUndirectedEdge(Mesh.Corner(Face, k), Mesh.Corner(Face, (k + 1) % 3))] == 1;
			}

			if (bOnBorder)
			{
				Worst = Mesh.FaceStiffness(Face);
				Victim = Face;
				VictimSlot = static_cast<int32>(Slot);
			}
		}

		if (Victim < 0 || Mesh.ComponentFaces[Mesh.Component[Mesh.Corner(Victim, 0)]] <= 1)
		{
			break;
		}

		if (!Engine.CanDropFace(Victim))
		{
			Refused[VictimSlot] = 1;
			continue;
		}

		for (int32 k = 0; k < 3; k++)
		{
			EdgeCount[JOULE::PackUndirectedEdge(Mesh.Corner(Victim, k), Mesh.Corner(Victim, (k + 1) % 3))]--;
		}

		Engine.DropFace(Victim);
		NumOps++;
	}

	return NumOps;
}

static void BuildVoxelGuard(const JOULE::FWorkMesh& Mesh, int32 Res, double AreaCap, JOULE::FVoxelGuard& Out)
{
	JOULE::MatX WorldPos(Mesh.NumVertSlots(), 3);
	for (int32 Vert = 0; Vert < Mesh.NumVertSlots(); Vert++)
	{
		WorldPos.row(Vert) = Mesh.Pos[Vert].transpose();
	}

	Out.Grid = JOULE::FitVoxelGrid(WorldPos, Res);
	Out.CrossSection = 1.0 / (Out.Grid.Scale * Out.Grid.Scale);
	Out.AreaCap = AreaCap;
	Out.Count.assign(static_cast<size_t>(Res) * Res * Res, 0);
	Out.FaceVoxel.assign(Mesh.NumFaceSlots(), 0);

	for (int32 Face = 0; Face < Mesh.NumFaceSlots(); Face++)
	{
		if (!Mesh.Alive(Face))
		{
			continue;
		}

		const JOULE::Vec3 Centroid = (Mesh.CornerPos(Face, 0) + Mesh.CornerPos(Face, 1) + Mesh.CornerPos(Face, 2)) / 3.0;
		Out.FaceVoxel[Face] = Out.Grid.Flat(Centroid);
		Out.Count[Out.FaceVoxel[Face]]++;
	}

	Out.Occupied0.assign(Out.Count.size(), 0);
	for (size_t Voxel = 0; Voxel < Out.Count.size(); Voxel++)
	{
		Out.Occupied0[Voxel] = Out.Count[Voxel] > 0 ? 1 : 0;
	}
}

static void BuildEnvelope(const JOULE::FWorkMesh& Mesh, double Eps, double MeanEdge, JOULE::FEnvelope& Out)
{
	Out.Eps = Eps;
	Out.SourcePos = Mesh.Pos;

	Out.SourceTri.reserve(Mesh.Tri.size());
	for (int32 Face = 0; Face < Mesh.NumFaceSlots(); Face++)
	{
		if (!Mesh.Alive(Face))
		{
			continue;
		}

		for (int32 k = 0; k < 3; k++)
		{
			Out.SourceTri.push_back(Mesh.Corner(Face, k));
		}
	}

	JOULE::Vec3 Lo = JOULE::Vec3::Constant(GBigCoord);
	for (const JOULE::Vec3& Point : Out.SourcePos)
	{
		Lo = Lo.cwiseMin(Point);
	}

	Out.Grid.Build(Out.SourcePos, Out.SourceTri, Lo, std::max(Eps, JOULE::GEnvelopeCellEdgeScale * MeanEdge));

	Out.FaceHead.assign(Mesh.NumFaceSlots(), -1);
	Out.PointNext.assign(Mesh.NumVertSlots(), -1);
	Out.FaceMark.assign(Mesh.NumFaceSlots(), -1);

	std::vector<uint8> Seeded(Mesh.NumVertSlots(), 0);
	for (int32 Face = 0; Face < Mesh.NumFaceSlots(); Face++)
	{
		if (!Mesh.Alive(Face))
		{
			continue;
		}

		for (int32 k = 0; k < 3; k++)
		{
			const int32 Vert = Mesh.Corner(Face, k);
			if (Seeded[Vert])
			{
				continue;
			}

			Seeded[Vert] = 1;
			Out.PointNext[Vert] = Out.FaceHead[Face];
			Out.FaceHead[Face] = Vert;
		}
	}
}

JOULE::FReduceStats JOULE::ReduceMesh(FMesh& Mesh, const FReduceOptions& Options)
{
	const double RunStart = ElapsedSeconds();
	FReduceStats Stats;
	Stats.NumVerts0 = Mesh.NumVerts();
	Stats.NumFaces0 = Mesh.NumFaces();

	if (Stats.NumVerts0 == 0 || Stats.NumFaces0 == 0)
	{
		return Stats;
	}

	FWorkMesh Work;
	Work.Pos.resize(Stats.NumVerts0);
	for (int32 Vert = 0; Vert < Stats.NumVerts0; Vert++)
	{
		Work.Pos[Vert] = Mesh.VRest.row(Vert).transpose();
	}

	Work.Tri.resize(static_cast<size_t>(Stats.NumFaces0) * 3);
	for (int32 Face = 0; Face < Stats.NumFaces0; Face++)
	{
		for (int32 k = 0; k < 3; k++)
		{
			Work.Tri[3 * Face + k] = Mesh.F(Face, k);
		}
	}

	Work.FDead.assign(Stats.NumFaces0, 0);

	const Vec3 BoxLo = Mesh.VRest.colwise().minCoeff().transpose();
	const Vec3 BoxHi = Mesh.VRest.colwise().maxCoeff().transpose();
	const Vec3 Center = (BoxLo + BoxHi) * 0.5;
	const double Diag = (BoxHi - BoxLo).norm();

	// Repair in the order each stage's input is ready: fuse what is coincident (manifold-gated),
	// separate what the source fused, agree on a winding, close the sub-tolerance cracks, split the
	// zero-area slits
	int32 WeldRefused = 0;
	WeldVertices(Work, Stats.Welded, Stats.FacesDropped, WeldRefused);
	SplitNonManifoldFans(Work, Stats.FanSplits);
	OrientFaces(Work, Stats.Flipped);

	for (int32 Pass = 0; Pass < GCrackPasses; Pass++)
	{
		const int32 Merged = CloseHairlineCracks(Work, GCrackTolRel * Diag);
		Stats.CrackMerged += Merged;
		if (Merged == 0)
		{
			break;
		}
	}

	for (int32 Round = 0; Round < GTJuncRounds; Round++)
	{
		int32 NewFaces = 0;
		const int32 Split = SplitTJunctions(Work, GTJuncTolRel * Diag, NewFaces);
		Stats.TJunctionSplits += Split;
		Stats.LoopsFilled += FillSmallLoops(Work, Diag, Stats.FillFaces);
		if (Split == 0)
		{
			break;
		}
	}

	Work.BuildIncidence();
	Work.BuildComponents();

	if (Options.bVerbose)
	{
		JOULE_LOG(Display, Reduce, "Repair: welded %d (%d gate-refused), dropped %d faces, %d fan splits, %d flips, %d crack merges, %d T-junction splits (%.2fs)",
			Stats.Welded, WeldRefused, Stats.FacesDropped, Stats.FanSplits, Stats.Flipped, Stats.CrackMerged,
			Stats.TJunctionSplits, ElapsedSeconds() - RunStart);
		JOULE_LOG(Display, Reduce, "Repair: filled %d pinhole loop(s) (+%d tris)", Stats.LoopsFilled, Stats.FillFaces);
	}

	FCollapseRules ConditionRules;
	ConditionRules.BorderEps = std::numeric_limits<double>::max();
	ConditionRules.AreaFloor = GSliverDegenerateArea;

	{
		FCollapseEngine Engine(Work, ConditionRules);
		Stats.ConditionedPre = ConditionSlivers(Engine);
	}

	if (Stats.ConditionedPre > 0)
	{
		Work.InvalidateEdgePartners();
		Work.BuildIncidence();
		Work.BuildComponents();
	}

	std::fill(Work.Mark.begin(), Work.Mark.end(), -1);

	FVoxelGuard Voxel;
	BuildVoxelGuard(Work, Options.CoverageRes, Options.AreaCap, Voxel);
	Voxel.Center = Center;
	Voxel.Diag = Diag;

	for (size_t Cell = 0; Cell < Voxel.Occupied0.size(); Cell++)
	{
		Stats.OccupiedVoxels += Voxel.Occupied0[Cell];
	}

	// Normalized frame from here: coordinates near +-0.5 keep the quadric accumulation, which squares
	// positions, well away from cancellation
	for (Vec3& Point : Work.Pos)
	{
		Point = (Point - Center) * (1.0 / Diag);
	}

	double SumEdge = 0.0;
	int32 NumLive = 0;
	std::vector<double> Areas;
	Areas.reserve(Work.NumFaceSlots());

	for (int32 Face = 0; Face < Work.NumFaceSlots(); Face++)
	{
		if (!Work.Alive(Face))
		{
			continue;
		}

		for (int32 k = 0; k < 3; k++)
		{
			SumEdge += (Work.CornerPos(Face, k) - Work.CornerPos(Face, (k + 1) % 3)).norm();
		}

		Areas.push_back(Work.FaceArea(Face));
		NumLive++;
	}

	if (NumLive == 0)
	{
		return Stats;
	}

	const double MeanEdge = SumEdge / (3.0 * NumLive);
	std::nth_element(Areas.begin(), Areas.begin() + Areas.size() / 2, Areas.end());
	const double MedianArea = Areas[Areas.size() / 2];

	FEnvelope Envelope;
	if (Options.MaxError > 0.0)
	{
		BuildEnvelope(Work, Options.MaxError, MeanEdge, Envelope);
	}

	FCollapseRules DecimateRules;
	DecimateRules.Envelope = &Envelope;
	DecimateRules.Voxel = &Voxel;
	DecimateRules.bQuadricPlacement = true;
	DecimateRules.BorderEps = Envelope.Eps;
	DecimateRules.AreaFloor = GAreaFloorRel * MedianArea;
	DecimateRules.MinEdge = GMinEdgeFloor;
	DecimateRules.FlipDot = GFlipDot;
	DecimateRules.QualityFloor = GQualFloor;

	{
		FCollapseEngine Engine(Work, DecimateRules);
		BuildQuadrics(Work, MeanEdge, Work.Quadrics);
		Stats.Collapses = static_cast<int32>(Decimate(Engine, Options.bVerbose, RunStart));
	}

	Work.InvalidateEdgePartners();
	Work.BuildIncidence();
	Work.BuildComponents();

	FCollapseRules PostConditionRules = ConditionRules;
	PostConditionRules.Envelope = &Envelope;
	PostConditionRules.BorderEps = Envelope.Eps;

	{
		FCollapseEngine Engine(Work, PostConditionRules);
		Stats.ConditionedPost = ConditionSlivers(Engine);
	}

	// Compact to output, back in world coordinates
	std::vector<Vec3> OutPos;
	std::vector<int32> OutTri;
	std::vector<int32> Remap(Work.NumVertSlots(), -1);

	for (int32 Face = 0; Face < Work.NumFaceSlots(); Face++)
	{
		if (!Work.Alive(Face))
		{
			continue;
		}

		for (int32 k = 0; k < 3; k++)
		{
			const int32 Vert = Work.Corner(Face, k);
			if (Remap[Vert] < 0)
			{
				Remap[Vert] = static_cast<int32>(OutPos.size());
				OutPos.push_back(Work.Pos[Vert] * Diag + Center);
			}

			OutTri.push_back(Remap[Vert]);
		}
	}

	Stats.NumVerts1 = static_cast<int32>(OutPos.size());
	Stats.NumFaces1 = static_cast<int32>(OutTri.size() / 3);

	Mesh.VRest.resize(Stats.NumVerts1, 3);
	for (int32 Vert = 0; Vert < Stats.NumVerts1; Vert++)
	{
		Mesh.VRest.row(Vert) = OutPos[Vert].transpose();
	}

	Mesh.F.resize(Stats.NumFaces1, 3);
	for (int32 Face = 0; Face < Stats.NumFaces1; Face++)
	{
		Mesh.F.row(Face) << OutTri[3 * Face], OutTri[3 * Face + 1], OutTri[3 * Face + 2];
	}

	Mesh.V = MatX::Zero(Stats.NumVerts1, 2);
	Mesh.Origin = VecXi(Stats.NumVerts1);
	for (int32 Vert = 0; Vert < Stats.NumVerts1; Vert++)
	{
		Mesh.Origin(Vert) = Vert;
	}

	Mesh.FixedVerts = {0};
	Mesh.Field.Invalidate(EFieldInvalidate::TopologyChanged);
	Mesh.ComputeFeatures();

	JOULE_LOG(Display, Reduce, "Res=%d cap=%g eps=%g : nV %d->%d  nF %d->%d (%dx)  collapses=%d  condition %d/%d  voxels %d (%.2fs)",
		Options.CoverageRes, Options.AreaCap, Options.MaxError, Stats.NumVerts0, Stats.NumVerts1,
		Stats.NumFaces0, Stats.NumFaces1, Stats.NumFaces0 / std::max(1, Stats.NumFaces1), Stats.Collapses,
		Stats.ConditionedPre, Stats.ConditionedPost, Stats.OccupiedVoxels, ElapsedSeconds() - RunStart);

	return Stats;
}
