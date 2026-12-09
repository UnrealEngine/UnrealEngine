// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Reduce/ClusterReduce.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/UnionFind.h"
#include "JOULECore/Internal/JOULE/Reduce/Reduce.h"
#include "JOULECore/Internal/JOULE/Reduce/WorkMesh.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"
#include "HAL/PlatformAtomics.h"
#include "HAL/PlatformTime.h"

#include <algorithm>
#include <limits>
#include <vector>

static constexpr int32  GClusterVertBatch        = 4096;
static constexpr int32  GClusterFaceBatch        = 4096;
static constexpr int32  GClusterBatch            = 64;
static constexpr int32  GClusterChunks           = 256;
static constexpr int32  GClusterMaxCells         = 256;
static constexpr int32  GClusterFaceKeyBits      = 21;
static constexpr int32  GClusterFillMinEdges     = 3;
static constexpr int32  GClusterFillMaxEdges     = 8;
static constexpr uint64 GClusterNoFaceKey        = ~0ull;
static constexpr double GClusterTinyExtent       = 1e-12;
static constexpr double GClusterDegenerateAreaRel = 1e-12;

struct FClusterWork
{
	/** Positions in the normalised frame */
	std::vector<JOULE::Vec3> Pos;

	/** Grid cell per vertex, then the union-find root */
	std::vector<int32> Key;

	/** Cluster id per vertex */
	std::vector<int32> ClusterId;

	/** Cluster count */
	int32 NumClusters = 0;
};

struct FCoarseMesh
{
	/** Representative per cluster, normalised frame */
	std::vector<JOULE::Vec3> Pos;

	/** Three cluster ids per face */
	std::vector<int32> Tri;

	/** Face dropped by the cleanup */
	std::vector<uint8> Dead;
};

struct FCoarseEdge
{
	bool operator<(const FCoarseEdge& Rhs) const
	{
		return Key != Rhs.Key ? Key < Rhs.Key : Face < Rhs.Face;
	}

	/** Undirected edge key */
	uint64 Key;

	/** Face owning the edge */
	int32 Face;

	/** Corner the edge starts at */
	int32 Corner;
};

struct FSpoke
{
	bool operator<(const FSpoke& Rhs) const
	{
		return Vert != Rhs.Vert ? Vert < Rhs.Vert : Face < Rhs.Face;
	}

	/** Far vertex of the spoke edge */
	int32 Vert;

	/** Local incident face index */
	int32 Face;
};

struct FHoleEdge
{
	/** Hole-side start vertex */
	int32 From;

	/** Hole-side end vertex */
	int32 To;
};

static int32 ChunkBegin(int32 Num, int32 NumChunks, int32 Chunk)
{
	return static_cast<int32>(static_cast<int64>(Num) * Chunk / NumChunks);
}

static int32 ScanMarks(const std::vector<uint8>& Mark, std::vector<int32>& OutId)
{
	const int32 Num = static_cast<int32>(Mark.size());
	const int32 NumChunks = FMath::Clamp(Num, 1, GClusterChunks);
	std::vector<int32> ChunkCount(NumChunks, 0);
	OutId.resize(Num);
	ParallelFor(TEXT("ClusterScanCount"), NumChunks, 1, [&](int32 Chunk)
	{
		int32 Count = 0;
		for (int32 i = ChunkBegin(Num, NumChunks, Chunk); i < ChunkBegin(Num, NumChunks, Chunk + 1); i++)
		{
			Count += Mark[i] != 0;
		}

		ChunkCount[Chunk] = Count;
	});

	int32 Total = 0;
	for (int32& Count : ChunkCount)
	{
		const int32 Start = Total;
		Total += Count;
		Count = Start;
	}

	ParallelFor(TEXT("ClusterScanFill"), NumChunks, 1, [&](int32 Chunk)
	{
		int32 Next = ChunkCount[Chunk];
		for (int32 i = ChunkBegin(Num, NumChunks, Chunk); i < ChunkBegin(Num, NumChunks, Chunk + 1); i++)
		{
			OutId[i] = Next;
			Next += Mark[i] != 0;
		}
	});

	return Total;
}

static void GridKeys(const JOULE::FWorkMesh& Mesh, const JOULE::Vec3& Center, double Diag, int32 Cells, FClusterWork& Work)
{
	const int32 NumVerts = Mesh.NumVertSlots();
	const int32 NumChunks = FMath::Clamp(NumVerts, 1, GClusterChunks);
	std::vector<JOULE::Vec3> ChunkLo(NumChunks, JOULE::Vec3::Constant(std::numeric_limits<double>::max()));
	std::vector<JOULE::Vec3> ChunkHi(NumChunks, JOULE::Vec3::Constant(-std::numeric_limits<double>::max()));
	ParallelFor(TEXT("ClusterBounds"), NumChunks, 1, [&](int32 Chunk)
	{
		for (int32 i = ChunkBegin(NumVerts, NumChunks, Chunk); i < ChunkBegin(NumVerts, NumChunks, Chunk + 1); i++)
		{
			ChunkLo[Chunk] = ChunkLo[Chunk].cwiseMin(Mesh.Pos[i]);
			ChunkHi[Chunk] = ChunkHi[Chunk].cwiseMax(Mesh.Pos[i]);
		}
	});

	JOULE::Vec3 Lo = ChunkLo[0];
	JOULE::Vec3 Hi = ChunkHi[0];
	for (int32 Chunk = 1; Chunk < NumChunks; Chunk++)
	{
		Lo = Lo.cwiseMin(ChunkLo[Chunk]);
		Hi = Hi.cwiseMax(ChunkHi[Chunk]);
	}

	const double InvDiag = 1.0 / FMath::Max(Diag, GClusterTinyExtent);
	const double CellScale = static_cast<double>(Cells) / FMath::Max((Hi - Lo).maxCoeff(), GClusterTinyExtent);
	Work.Pos.resize(NumVerts);
	Work.Key.resize(NumVerts);
	ParallelFor(TEXT("ClusterKeys"), NumVerts, GClusterVertBatch, [&](int32 Vert)
	{
		const JOULE::Vec3 Unit = (Mesh.Pos[Vert] - Lo) * CellScale;
		const int32 X = FMath::Clamp(static_cast<int32>(Unit.x()), 0, Cells - 1);
		const int32 Y = FMath::Clamp(static_cast<int32>(Unit.y()), 0, Cells - 1);
		const int32 Z = FMath::Clamp(static_cast<int32>(Unit.z()), 0, Cells - 1);
		Work.Key[Vert] = X + Cells * (Y + Cells * Z);
		Work.Pos[Vert] = (Mesh.Pos[Vert] - Center) * InvDiag;
	});
}

static int32 FindRoot(std::vector<int32>& Parent, int32 Vert)
{
	for (;;)
	{
		const int32 Up = FPlatformAtomics::AtomicRead_Relaxed(&Parent[Vert]);
		if (Up == Vert)
		{
			return Vert;
		}

		const int32 Grand = FPlatformAtomics::AtomicRead_Relaxed(&Parent[Up]);
		FPlatformAtomics::AtomicStore_Relaxed(&Parent[Vert], Grand);
		Vert = Grand;
	}
}

static void Unite(std::vector<int32>& Parent, int32 A, int32 B)
{
	for (;;)
	{
		A = FindRoot(Parent, A);
		B = FindRoot(Parent, B);
		if (A == B)
		{
			return;
		}

		// The larger root hangs under the smaller one, so links always point down in index
		if (A < B)
		{
			std::swap(A, B);
		}

		if (FPlatformAtomics::InterlockedCompareExchange(&Parent[A], B, A) == A)
		{
			return;
		}
	}
}

static int32 CountKeys(int32 KeyRange, const FClusterWork& Work)
{
	std::vector<uint8> Mark(KeyRange, 0);
	const int32 NumVerts = static_cast<int32>(Work.Key.size());
	ParallelFor(TEXT("ClusterMarkCells"), NumVerts, GClusterVertBatch, [&](int32 Vert)
	{
		Mark[Work.Key[Vert]] = 1;
	});

	std::vector<int32> Id;

	return ScanMarks(Mark, Id);
}

static void SplitByConnectivity(const JOULE::FWorkMesh& Mesh, FClusterWork& Work)
{
	const int32 NumVerts = Mesh.NumVertSlots();
	const int32 NumFaces = Mesh.NumFaceSlots();
	std::vector<int32> Parent(NumVerts);
	ParallelFor(TEXT("ClusterUnionInit"), NumVerts, GClusterVertBatch, [&](int32 Vert)
	{
		Parent[Vert] = Vert;
	});

	ParallelFor(TEXT("ClusterUnionEdges"), NumFaces, GClusterFaceBatch, [&](int32 Face)
	{
		for (int32 k = 0; k < 3; k++)
		{
			const int32 A = Mesh.Corner(Face, k);
			const int32 B = Mesh.Corner(Face, (k + 1) % 3);
			if (Work.Key[A] == Work.Key[B])
			{
				Unite(Parent, A, B);
			}
		}
	});

	ParallelFor(TEXT("ClusterUnionRoots"), NumVerts, GClusterVertBatch, [&](int32 Vert)
	{
		Work.Key[Vert] = FindRoot(Parent, Vert);
	});
}

static void AssignClusterIds(FClusterWork& Work)
{
	const int32 NumVerts = static_cast<int32>(Work.Key.size());
	std::vector<uint8> Mark(NumVerts, 0);
	ParallelFor(TEXT("ClusterMarkRoots"), NumVerts, GClusterVertBatch, [&](int32 Vert)
	{
		Mark[Work.Key[Vert]] = 1;
	});

	std::vector<int32> Id;
	Work.NumClusters = ScanMarks(Mark, Id);
	Work.ClusterId.resize(NumVerts);
	ParallelFor(TEXT("ClusterIds"), NumVerts, GClusterVertBatch, [&](int32 Vert)
	{
		Work.ClusterId[Vert] = Id[Work.Key[Vert]];
	});
}

static void PlaceCentroids(const FClusterWork& Work, FCoarseMesh& Coarse)
{
	const int32 NumVerts = static_cast<int32>(Work.ClusterId.size());
	const int32 NumClusters = Work.NumClusters;

	// Members per cluster
	std::vector<int32> Count(NumClusters + 1, 0);
	ParallelFor(TEXT("ClusterCount"), NumVerts, GClusterVertBatch, [&](int32 Vert)
	{
		FPlatformAtomics::InterlockedIncrement(&Count[Work.ClusterId[Vert]]);
	});

	std::vector<int32> Offset(NumClusters + 1, 0);
	for (int32 Cluster = 0; Cluster < NumClusters; Cluster++)
	{
		Offset[Cluster + 1] = Offset[Cluster] + Count[Cluster];
	}

	std::vector<int32> Cursor(Offset.begin(), Offset.end() - 1);
	std::vector<int32> Member(NumVerts);
	// Note: Intentionally serial for determinism. (Centroid sums depend on members staying in vertex order.)
	for (int32 Vert = 0; Vert < NumVerts; ++Vert)
	{
		Member[Cursor[Work.ClusterId[Vert]]++] = Vert;
	}

	Coarse.Pos.resize(NumClusters);
	ParallelFor(TEXT("ClusterCentroid"), NumClusters, GClusterBatch, [&](int32 Cluster)
	{
		JOULE::Vec3 Sum = JOULE::Vec3::Zero();
		for (int32 i = Offset[Cluster]; i < Offset[Cluster + 1]; i++)
		{
			Sum += Work.Pos[Member[i]];
		}

		Coarse.Pos[Cluster] = Sum / static_cast<double>(Offset[Cluster + 1] - Offset[Cluster]);
	});
}

static uint64 FaceKey(int32 A, int32 B, int32 C)
{
	// Rotate the smallest id first so the winding survives the canonical form
	if (B < A && B <= C)
	{
		std::swap(A, B);
		std::swap(B, C);
	}
	else if (C < A && C < B)
	{
		std::swap(A, C);
		std::swap(B, C);
	}

	return (static_cast<uint64>(A) << (2 * GClusterFaceKeyBits)) | (static_cast<uint64>(B) << GClusterFaceKeyBits) | static_cast<uint64>(C);
}

static void ExtractFaces(const JOULE::FWorkMesh& Mesh, const FClusterWork& Work, FCoarseMesh& Coarse, JOULE::FClusterReduceStats& OutStats)
{
	const int32 NumFaces = Mesh.NumFaceSlots();
	const uint64 Mask = (1ull << GClusterFaceKeyBits) - 1;

	// Fine faces that still span three clusters
	std::vector<uint64> Keys(NumFaces);
	ParallelFor(TEXT("ClusterFaceKeys"), NumFaces, GClusterFaceBatch, [&](int32 Face)
	{
		const int32 A = Work.ClusterId[Mesh.Corner(Face, 0)];
		const int32 B = Work.ClusterId[Mesh.Corner(Face, 1)];
		const int32 C = Work.ClusterId[Mesh.Corner(Face, 2)];
		const bool bDistinct = A != B && B != C && A != C;
		Keys[Face] = bDistinct && Mesh.Alive(Face) ? FaceKey(A, B, C) : GClusterNoFaceKey;
	});

	std::vector<uint64> Candidates;
	for (uint64 Key : Keys)
	{
		if (Key != GClusterNoFaceKey)
		{
			Candidates.push_back(Key);
		}
	}

	OutStats.NumCandidateFaces = static_cast<int32>(Candidates.size());
	std::sort(Candidates.begin(), Candidates.end());

	// Unique keys with their multiplicity
	std::vector<uint64> Unique;
	std::vector<int32> Multiplicity;
	for (size_t i = 0; i < Candidates.size(); i++)
	{
		if (i > 0 && Candidates[i] == Candidates[i - 1])
		{
			Multiplicity.back()++;
			continue;
		}

		Unique.push_back(Candidates[i]);
		Multiplicity.push_back(1);
	}

	// Where both windings occur the majority keeps the face
	Coarse.Tri.clear();
	for (size_t Index = 0; Index < Unique.size(); Index++)
	{
		const uint64 Key = Unique[Index];
		const int32 A = static_cast<int32>(Key >> (2 * GClusterFaceKeyBits));
		const int32 B = static_cast<int32>((Key >> GClusterFaceKeyBits) & Mask);
		const int32 C = static_cast<int32>(Key & Mask);
		const uint64 Reverse = FaceKey(A, C, B);
		const auto At = std::lower_bound(Unique.begin(), Unique.end(), Reverse);
		if (At != Unique.end() && *At == Reverse)
		{
			const int32 Other = static_cast<int32>(At - Unique.begin());
			const bool bLoses = Multiplicity[Other] > Multiplicity[Index] || (Multiplicity[Other] == Multiplicity[Index] && Reverse < Key);
			if (bLoses)
			{
				OutStats.NumWindingDrops++;
				continue;
			}
		}

		Coarse.Tri.push_back(A);
		Coarse.Tri.push_back(B);
		Coarse.Tri.push_back(C);
	}

	Coarse.Dead.assign(Coarse.Tri.size() / 3, 0);
}

static int32 NumCoarseFaces(const FCoarseMesh& Coarse)
{
	return static_cast<int32>(Coarse.Tri.size() / 3);
}

static double CoarseArea(const FCoarseMesh& Coarse, int32 Face)
{
	const JOULE::Vec3& P0 = Coarse.Pos[Coarse.Tri[3 * Face]];
	const JOULE::Vec3& P1 = Coarse.Pos[Coarse.Tri[3 * Face + 1]];
	const JOULE::Vec3& P2 = Coarse.Pos[Coarse.Tri[3 * Face + 2]];

	return 0.5 * (P1 - P0).cross(P2 - P0).norm();
}

static void BuildCoarseEdges(const FCoarseMesh& Coarse, std::vector<FCoarseEdge>& OutEdges)
{
	OutEdges.clear();
	for (int32 Face = 0; Face < NumCoarseFaces(Coarse); Face++)
	{
		if (Coarse.Dead[Face])
		{
			continue;
		}

		for (int32 k = 0; k < 3; k++)
		{
			OutEdges.push_back({JOULE::PackUndirectedEdge(Coarse.Tri[3 * Face + k], Coarse.Tri[3 * Face + (k + 1) % 3]), Face, k});
		}
	}

	std::sort(OutEdges.begin(), OutEdges.end());
}

static bool EdgeExists(const std::vector<FCoarseEdge>& Edges, uint64 Key)
{
	const auto At = std::lower_bound(Edges.begin(), Edges.end(), FCoarseEdge{Key, -1, 0});

	return At != Edges.end() && At->Key == Key;
}

static void BuildIncident(const FCoarseMesh& Coarse, std::vector<std::vector<int32>>& OutIncident)
{
	OutIncident.assign(Coarse.Pos.size(), std::vector<int32>());
	for (int32 Face = 0; Face < NumCoarseFaces(Coarse); Face++)
	{
		if (Coarse.Dead[Face])
		{
			continue;
		}

		for (int32 k = 0; k < 3; k++)
		{
			OutIncident[Coarse.Tri[3 * Face + k]].push_back(Face);
		}
	}
}

/** Labels each incident face with its fan around Vert, returns the fan count */
static int32 LabelFans(const FCoarseMesh& Coarse, const std::vector<int32>& Faces, int32 Vert, std::vector<FSpoke>& Scratch, std::vector<int32>& OutLabel)
{
	Scratch.clear();
	for (int32 Local = 0; Local < static_cast<int32>(Faces.size()); Local++)
	{
		for (int32 k = 0; k < 3; k++)
		{
			const int32 Other = Coarse.Tri[3 * Faces[Local] + k];
			if (Other != Vert)
			{
				Scratch.push_back({Other, Local});
			}
		}
	}

	std::sort(Scratch.begin(), Scratch.end());
	JOULE::FUnionFind Fans(static_cast<int32>(Faces.size()));
	for (size_t i = 1; i < Scratch.size(); i++)
	{
		if (Scratch[i].Vert == Scratch[i - 1].Vert)
		{
			Fans.Union(Scratch[i].Face, Scratch[i - 1].Face);
		}
	}

	OutLabel.assign(Faces.size(), -1);
	int32 Count = 0;
	for (int32 Local = 0; Local < static_cast<int32>(Faces.size()); Local++)
	{
		const int32 Root = Fans.Find(Local);
		if (OutLabel[Root] < 0)
		{
			OutLabel[Root] = Count++;
		}

		OutLabel[Local] = OutLabel[Root];
	}

	return Count;
}

static void DropDegenerateFaces(FCoarseMesh& Coarse, JOULE::FClusterReduceStats& OutStats)
{
	JOULE::Vec3 Lo = JOULE::Vec3::Constant(std::numeric_limits<double>::max());
	JOULE::Vec3 Hi = JOULE::Vec3::Constant(-std::numeric_limits<double>::max());
	for (const JOULE::Vec3& P : Coarse.Pos)
	{
		Lo = Lo.cwiseMin(P);
		Hi = Hi.cwiseMax(P);
	}

	const double MinArea = GClusterDegenerateAreaRel * (Hi - Lo).squaredNorm();
	for (int32 Face = 0; Face < NumCoarseFaces(Coarse); Face++)
	{
		const int32 A = Coarse.Tri[3 * Face];
		const int32 B = Coarse.Tri[3 * Face + 1];
		const int32 C = Coarse.Tri[3 * Face + 2];
		if (!Coarse.Dead[Face] && (A == B || B == C || A == C || CoarseArea(Coarse, Face) <= MinArea))
		{
			Coarse.Dead[Face] = 1;
			OutStats.NumDegenerateDrops++;
		}
	}
}

static void DropNonManifoldFaces(FCoarseMesh& Coarse, JOULE::FClusterReduceStats& OutStats)
{
	std::vector<FCoarseEdge> Edges;
	BuildCoarseEdges(Coarse, Edges);
	std::vector<int32> Run;
	for (size_t i = 0; i < Edges.size();)
	{
		size_t j = i + 1;
		while (j < Edges.size() && Edges[j].Key == Edges[i].Key)
		{
			j++;
		}

		// Keep the two largest faces on an edge with more than two
		if (j - i > 2)
		{
			Run.clear();
			for (size_t k = i; k < j; k++)
			{
				Run.push_back(Edges[k].Face);
			}

			std::sort(Run.begin(), Run.end(), [&Coarse](int32 L, int32 R)
			{
				return CoarseArea(Coarse, L) > CoarseArea(Coarse, R);
			});
			for (size_t k = 2; k < Run.size(); k++)
			{
				OutStats.NumNonManifoldDrops += Coarse.Dead[Run[k]] == 0;
				Coarse.Dead[Run[k]] = 1;
			}
		}

		i = j;
	}
}

static bool SharedEdgeOpposes(const FCoarseMesh& Coarse, int32 Face, int32 Other)
{
	for (int32 k = 0; k < 3; k++)
	{
		const int32 A = Coarse.Tri[3 * Face + k];
		const int32 B = Coarse.Tri[3 * Face + (k + 1) % 3];
		for (int32 m = 0; m < 3; m++)
		{
			if (Coarse.Tri[3 * Other + m] == A && Coarse.Tri[3 * Other + (m + 1) % 3] == B)
			{
				return false;
			}
		}
	}

	return true;
}

static void OrientFaces(FCoarseMesh& Coarse, JOULE::FClusterReduceStats& OutStats)
{
	const int32 NumFaces = NumCoarseFaces(Coarse);
	std::vector<FCoarseEdge> Edges;
	BuildCoarseEdges(Coarse, Edges);

	// Neighbour pairs across two-face edges
	std::vector<int32> Count(NumFaces + 1, 0);
	std::vector<int32> Pairs;
	for (size_t i = 0; i + 1 < Edges.size(); i++)
	{
		const bool bPair = Edges[i].Key == Edges[i + 1].Key && (i + 2 >= Edges.size() || Edges[i + 2].Key != Edges[i].Key) && (i == 0 || Edges[i - 1].Key != Edges[i].Key);
		if (bPair)
		{
			Count[Edges[i].Face]++;
			Count[Edges[i + 1].Face]++;
			Pairs.push_back(Edges[i].Face);
			Pairs.push_back(Edges[i + 1].Face);
		}
	}

	std::vector<int32> Offset(NumFaces + 1, 0);
	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		Offset[Face + 1] = Offset[Face] + Count[Face];
	}

	std::vector<int32> Cursor(Offset.begin(), Offset.end() - 1);
	std::vector<int32> Neighbour(Offset[NumFaces]);
	for (size_t i = 0; i < Pairs.size(); i += 2)
	{
		Neighbour[Cursor[Pairs[i]]++] = Pairs[i + 1];
		Neighbour[Cursor[Pairs[i + 1]]++] = Pairs[i];
	}

	// Breadth-first from each unvisited face; a visited neighbour that still disagrees is unorientable
	std::vector<uint8> Visited(NumFaces, 0);
	std::vector<int32> Queue;
	for (int32 Seed = 0; Seed < NumFaces; Seed++)
	{
		if (Coarse.Dead[Seed] || Visited[Seed])
		{
			continue;
		}

		Visited[Seed] = 1;
		Queue.assign(1, Seed);
		for (size_t Head = 0; Head < Queue.size(); Head++)
		{
			const int32 Face = Queue[Head];
			if (Coarse.Dead[Face])
			{
				continue;
			}

			for (int32 i = Offset[Face]; i < Offset[Face + 1]; i++)
			{
				const int32 Other = Neighbour[i];
				if (Coarse.Dead[Other])
				{
					continue;
				}

				const bool bConsistent = SharedEdgeOpposes(Coarse, Face, Other);
				if (!Visited[Other])
				{
					Visited[Other] = 1;
					if (!bConsistent)
					{
						std::swap(Coarse.Tri[3 * Other + 1], Coarse.Tri[3 * Other + 2]);
						OutStats.NumFlips++;
					}

					Queue.push_back(Other);
				}
				else if (!bConsistent)
				{
					Coarse.Dead[Other] = 1;
					OutStats.NumOrientDrops++;
				}
			}
		}
	}
}

static void SplitNonManifoldVerts(FCoarseMesh& Coarse, JOULE::FClusterReduceStats& OutStats)
{
	const int32 NumVerts = static_cast<int32>(Coarse.Pos.size());
	std::vector<std::vector<int32>> Incident;
	BuildIncident(Coarse, Incident);
	std::vector<FSpoke> Scratch;
	std::vector<int32> Label;
	for (int32 Vert = 0; Vert < NumVerts; Vert++)
	{
		if (Incident[Vert].empty() || LabelFans(Coarse, Incident[Vert], Vert, Scratch, Label) <= 1)
		{
			continue;
		}

		// Every fan beyond the first gets its own copy of the vertex
		const int32 FirstCopy = static_cast<int32>(Coarse.Pos.size());
		const int32 NumFans = *std::max_element(Label.begin(), Label.end()) + 1;
		for (int32 Fan = 1; Fan < NumFans; Fan++)
		{
			Coarse.Pos.push_back(Coarse.Pos[Vert]);
		}

		for (int32 Local = 0; Local < static_cast<int32>(Incident[Vert].size()); Local++)
		{
			if (Label[Local] == 0)
			{
				continue;
			}

			const int32 Face = Incident[Vert][Local];
			for (int32 k = 0; k < 3; k++)
			{
				if (Coarse.Tri[3 * Face + k] == Vert)
				{
					Coarse.Tri[3 * Face + k] = FirstCopy + Label[Local] - 1;
				}
			}
		}

		OutStats.NumVertSplits++;
	}
}

static void FillSmallHoles(FCoarseMesh& Coarse, JOULE::FClusterReduceStats& OutStats)
{
	const int32 NumVerts = static_cast<int32>(Coarse.Pos.size());
	std::vector<FCoarseEdge> Edges;
	BuildCoarseEdges(Coarse, Edges);

	// Boundary half-edges reversed onto the hole side
	std::vector<FHoleEdge> Hole;
	std::vector<int32> StartAt(NumVerts, -1);
	std::vector<uint8> Ambiguous(NumVerts, 0);
	for (size_t i = 0; i < Edges.size();)
	{
		size_t j = i + 1;
		while (j < Edges.size() && Edges[j].Key == Edges[i].Key)
		{
			j++;
		}

		if (j - i == 1)
		{
			const int32 From = Coarse.Tri[3 * Edges[i].Face + Edges[i].Corner];
			const int32 To = Coarse.Tri[3 * Edges[i].Face + (Edges[i].Corner + 1) % 3];
			Ambiguous[To] |= StartAt[To] >= 0;
			StartAt[To] = static_cast<int32>(Hole.size());
			Hole.push_back({To, From});
		}

		i = j;
	}

	// Walk each loop, fan-fill the short simple ones
	std::vector<uint8> Visited(Hole.size(), 0);
	std::vector<int32> Loop;
	for (size_t Start = 0; Start < Hole.size(); Start++)
	{
		if (Visited[Start])
		{
			continue;
		}

		Loop.clear();
		bool bClosed = false;
		bool bClean = true;
		int32 Edge = static_cast<int32>(Start);
		while (Edge >= 0 && !Visited[Edge] && static_cast<int32>(Loop.size()) <= GClusterFillMaxEdges)
		{
			Visited[Edge] = 1;
			Loop.push_back(Hole[Edge].From);
			bClean &= Ambiguous[Hole[Edge].From] == 0;
			const int32 Next = Hole[Edge].To;
			if (Next == Hole[Start].From)
			{
				bClosed = true;
				break;
			}

			Edge = StartAt[Next];
		}

		const int32 NumLoopEdges = static_cast<int32>(Loop.size());
		if (!bClosed || NumLoopEdges < GClusterFillMinEdges || NumLoopEdges > GClusterFillMaxEdges)
		{
			continue;
		}

		// A loop through two coincident copies of a split vertex is a pinched slit, not a hole
		for (int32 i = 0; i < NumLoopEdges && bClean; i++)
		{
			for (int32 j = i + 1; j < NumLoopEdges && bClean; j++)
			{
				bClean = Coarse.Pos[Loop[i]] != Coarse.Pos[Loop[j]];
			}
		}

		// The first fan root whose diagonals are all new edges fills the hole
		int32 Root = -1;
		for (int32 Candidate = 0; Candidate < NumLoopEdges && Root < 0 && bClean; Candidate++)
		{
			bool bFree = true;
			for (int32 i = 2; i + 1 < NumLoopEdges; i++)
			{
				bFree &= !EdgeExists(Edges, JOULE::PackUndirectedEdge(Loop[Candidate], Loop[(Candidate + i) % NumLoopEdges]));
			}

			Root = bFree ? Candidate : -1;
		}

		if (Root < 0)
		{
			OutStats.NumHolesSkipped++;
			continue;
		}

		for (int32 i = 1; i + 1 < NumLoopEdges; i++)
		{
			Coarse.Tri.push_back(Loop[Root]);
			Coarse.Tri.push_back(Loop[(Root + i) % NumLoopEdges]);
			Coarse.Tri.push_back(Loop[(Root + i + 1) % NumLoopEdges]);
			Coarse.Dead.push_back(0);
		}

		OutStats.NumHolesFilled++;
	}
}

static void DropSmallComponents(FCoarseMesh& Coarse, int32 MinFaces, JOULE::FClusterReduceStats& OutStats)
{
	const int32 NumFaces = NumCoarseFaces(Coarse);
	std::vector<FCoarseEdge> Edges;
	BuildCoarseEdges(Coarse, Edges);
	JOULE::FUnionFind Components(NumFaces);
	for (size_t i = 1; i < Edges.size(); i++)
	{
		if (Edges[i].Key == Edges[i - 1].Key)
		{
			Components.Union(Edges[i].Face, Edges[i - 1].Face);
		}
	}

	std::vector<int32> ComponentFaces(NumFaces, 0);
	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		if (!Coarse.Dead[Face])
		{
			ComponentFaces[Components.Find(Face)]++;
		}
	}

	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		if (!Coarse.Dead[Face] && ComponentFaces[Components.Find(Face)] < MinFaces)
		{
			Coarse.Dead[Face] = 1;
			OutStats.NumComponentDrops++;
		}
	}
}

static void WriteWorkMesh(const FCoarseMesh& Coarse, JOULE::FWorkMesh& Mesh)
{
	const int32 NumVerts = static_cast<int32>(Coarse.Pos.size());
	std::vector<int32> VertMap(NumVerts, -1);
	Mesh.Tri.clear();
	for (int32 Face = 0; Face < NumCoarseFaces(Coarse); Face++)
	{
		if (Coarse.Dead[Face])
		{
			continue;
		}

		for (int32 k = 0; k < 3; k++)
		{
			VertMap[Coarse.Tri[3 * Face + k]] = 0;
			Mesh.Tri.push_back(Coarse.Tri[3 * Face + k]);
		}
	}

	Mesh.Pos.clear();
	for (int32 Vert = 0; Vert < NumVerts; Vert++)
	{
		if (VertMap[Vert] == 0)
		{
			VertMap[Vert] = static_cast<int32>(Mesh.Pos.size());
			Mesh.Pos.push_back(Coarse.Pos[Vert]);
		}
	}

	for (int32& Corner : Mesh.Tri)
	{
		Corner = VertMap[Corner];
	}

	Mesh.FDead.assign(Mesh.Tri.size() / 3, 0);
	Mesh.InvalidateEdgePartners();
}

void JOULE::ClusterReduce(FWorkMesh& Work, const FReduceOptions& Options, const Vec3& Center, double Diag, FClusterReduceStats& OutStats)
{
	OutStats = FClusterReduceStats();
	const double TimeStart = FPlatformTime::Seconds();
	const int32 Cells = FMath::Clamp(Options.ClusterCells, 1, GClusterMaxCells);

	// Grid cells split by mesh connectivity, one centroid per cluster
	FClusterWork Cluster;
	GridKeys(Work, Center, Diag, Cells, Cluster);
	OutStats.NumCells = CountKeys(Cells * Cells * Cells, Cluster);
	SplitByConnectivity(Work, Cluster);
	AssignClusterIds(Cluster);
	OutStats.NumClusters = Cluster.NumClusters;

	FCoarseMesh Coarse;
	PlaceCentroids(Cluster, Coarse);
	ExtractFaces(Work, Cluster, Coarse, OutStats);
	const double TimeCluster = FPlatformTime::Seconds();

	// The pipeline downstream runs no repair, so the coarse leaves here as a consistently wound 2-manifold
	DropDegenerateFaces(Coarse, OutStats);
	DropNonManifoldFaces(Coarse, OutStats);
	OrientFaces(Coarse, OutStats);
	SplitNonManifoldVerts(Coarse, OutStats);
	FillSmallHoles(Coarse, OutStats);
	DropSmallComponents(Coarse, Options.ClusterMinComponentFaces, OutStats);
	WriteWorkMesh(Coarse, Work);
	const double TimeClean = FPlatformTime::Seconds();

	OutStats.ClusterSeconds = TimeCluster - TimeStart;
	OutStats.CleanSeconds = TimeClean - TimeCluster;

	JOULE_LOG(Display, Reduce, "Cluster reduce: %d cells -> %d clusters (grid %d), %d candidate faces, %d winding drops -> %d verts / %d faces; cleanup: %d degenerate, %d non-manifold, %d flips, %d unorientable, %d vert splits, %d holes filled (%d skipped), %d component faces dropped (%.1f ms cluster, %.1f ms cleanup)",
		OutStats.NumCells, OutStats.NumClusters, Cells, OutStats.NumCandidateFaces, OutStats.NumWindingDrops,
		Work.NumVertSlots(), Work.NumFaceSlots(), OutStats.NumDegenerateDrops, OutStats.NumNonManifoldDrops, OutStats.NumFlips,
		OutStats.NumOrientDrops, OutStats.NumVertSplits, OutStats.NumHolesFilled, OutStats.NumHolesSkipped, OutStats.NumComponentDrops,
		1000.0 * OutStats.ClusterSeconds, 1000.0 * OutStats.CleanSeconds);
}
