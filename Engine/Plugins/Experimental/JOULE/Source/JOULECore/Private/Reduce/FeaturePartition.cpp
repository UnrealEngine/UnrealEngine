// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Reduce/FeaturePartition.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Reduce/WorkMesh.h"
#include "Async/ParallelFor.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "HAL/Platform.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/AssertionMacros.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numeric>
#include <vector>

static constexpr int32  GFeatureMinInitialSeeds  = 8;
static constexpr int32  GFeatureMaxCapRounds     = 60;
static constexpr double GFeatureSpreadPercentile = 0.95;
static constexpr double GFeatureSizePercentileLo = 0.05;
static constexpr int32  GFeatureDirtyRings       = 1;
static constexpr int32  GFeatureFaceBatch        = 8192;
static constexpr int32  GFeatureChunkFaces       = 65536;
static constexpr int32  GFeatureMaxChunks        = 256;
static constexpr double GFeatureRadToDeg         = 57.29577951308232;
static constexpr double GFeaturePercent          = 100.0;
static constexpr double GFeatureTinyExtent       = 1e-12;
static constexpr uint64 GFeatureSplitMixGamma    = 0x9E3779B97F4A7C15ull;
static constexpr uint64 GFeatureSplitMixMulA     = 0xBF58476D1CE4E5B9ull;
static constexpr uint64 GFeatureSplitMixMulB     = 0x94D049BB133111EBull;

struct FFeatureMortonFace
{
	bool operator<(const FFeatureMortonFace& Rhs) const
	{
		return Code != Rhs.Code ? Code < Rhs.Code : Face < Rhs.Face;
	}

	/** Morton code of the face centroid */
	uint64 Code;

	/** Face id */
	int32 Face;
};

static uint64 FeatureSplitMix64(uint64& State)
{
	State += GFeatureSplitMixGamma;
	uint64 Z = State;
	Z = (Z ^ (Z >> 30)) * GFeatureSplitMixMulA;
	Z = (Z ^ (Z >> 27)) * GFeatureSplitMixMulB;

	return Z ^ (Z >> 31);
}

static uint64 FeatureSpreadBits(uint32 V)
{
	uint64 X = V & ((1u << JOULE::GFeatureMortonBits) - 1);
	X = (X | (X << 32)) & 0x1F00000000FFFFull;
	X = (X | (X << 16)) & 0x1F0000FF0000FFull;
	X = (X | (X << 8)) & 0x100F00F00F00F00Full;
	X = (X | (X << 4)) & 0x10C30C30C30C30C3ull;
	X = (X | (X << 2)) & 0x1249249249249249ull;

	return X;
}

static int32 FeatureFindRoot(std::vector<int32>& Parent, int32 X)
{
	while (Parent[X] != X)
	{
		Parent[X] = Parent[Parent[X]];
		X = Parent[X];
	}

	return X;
}

static void FeatureOpenFace(JOULE::FFloodFace& Face)
{
	Face.Label = -1;
	Face.HeapPos = -1;
	Face.BestCost = std::numeric_limits<double>::infinity();
}

uint64 JOULE::FeatureMortonCode(const Vec3& Unit)
{
	const uint32 X = static_cast<uint32>(std::clamp(Unit.x(), 0.0, GFeatureMortonMax));
	const uint32 Y = static_cast<uint32>(std::clamp(Unit.y(), 0.0, GFeatureMortonMax));
	const uint32 Z = static_cast<uint32>(std::clamp(Unit.z(), 0.0, GFeatureMortonMax));

	return FeatureSpreadBits(X) | (FeatureSpreadBits(Y) << 1) | (FeatureSpreadBits(Z) << 2);
}

void JOULE::ReorderFeatureMesh(FFeatureMesh& Mesh)
{
	const int32 NumFaces = Mesh.NumFaces();
	const int32 NumVerts = Mesh.NumVerts();

	Vec3 Lo = Vec3::Constant(std::numeric_limits<double>::max());
	Vec3 Hi = Vec3::Constant(-std::numeric_limits<double>::max());
	for (const Vec3& P : Mesh.Pos)
	{
		Lo = Lo.cwiseMin(P);
		Hi = Hi.cwiseMax(P);
	}

	const Vec3 Extent = (Hi - Lo).cwiseMax(Vec3::Constant(GFeatureTinyExtent));
	std::vector<FFeatureMortonFace> Ordered(NumFaces);
	ParallelFor(TEXT("FeatureMortonCodes"), NumFaces, GFeatureFaceBatch, [&](int32 Face)
	{
		const Vec3 Centroid = (Mesh.Pos[Mesh.Tri[3 * Face]] + Mesh.Pos[Mesh.Tri[3 * Face + 1]] + Mesh.Pos[Mesh.Tri[3 * Face + 2]]) / 3.0;
		const Vec3 Unit = (Centroid - Lo).cwiseQuotient(Extent) * GFeatureMortonMax;
		Ordered[Face] = {FeatureMortonCode(Unit), Face};
	});

	std::sort(Ordered.begin(), Ordered.end());

	// Faces in Morton order, vertices in order of first use
	std::vector<int32> NewTri(Mesh.Tri.size());
	std::vector<int32> VertMap(NumVerts, -1);
	int32 NumUsed = 0;
	for (int32 i = 0; i < NumFaces; i++)
	{
		for (int32 k = 0; k < 3; k++)
		{
			const int32 Vert = Mesh.Tri[3 * Ordered[i].Face + k];
			if (VertMap[Vert] < 0)
			{
				VertMap[Vert] = NumUsed++;
			}

			NewTri[3 * i + k] = VertMap[Vert];
		}
	}

	std::vector<Vec3> NewPos(NumUsed);
	for (int32 Vert = 0; Vert < NumVerts; Vert++)
	{
		if (VertMap[Vert] >= 0)
		{
			NewPos[VertMap[Vert]] = Mesh.Pos[Vert];
		}
	}

	Mesh.Tri.swap(NewTri);
	Mesh.Pos.swap(NewPos);
}

void JOULE::BuildFeatureAdjacency(const FFeatureMesh& Mesh, FFeatureAdjacency& Out)
{
	const int32 NumFaces = Mesh.NumFaces();
	const int32 NumVerts = Mesh.NumVerts();

	// Vertex -> faces
	Out.VertexStart.assign(NumVerts + 1, 0);
	for (int32 Corner : Mesh.Tri)
	{
		Out.VertexStart[Corner + 1]++;
	}

	for (int32 Vert = 0; Vert < NumVerts; Vert++)
	{
		Out.VertexStart[Vert + 1] += Out.VertexStart[Vert];
	}

	std::vector<int32> Cursor(Out.VertexStart.begin(), Out.VertexStart.end() - 1);
	Out.VertexFaces.resize(Mesh.Tri.size());
	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		for (int32 k = 0; k < 3; k++)
		{
			Out.VertexFaces[Cursor[Mesh.Tri[3 * Face + k]]++] = Face;
		}
	}

	// Face across each edge, boundary where no other face carries it
	Out.FaceAcross.assign(Mesh.Tri.size(), -1);
	std::vector<uint8> EdgeBoundary(Mesh.Tri.size(), 0);
	ParallelFor(TEXT("FeatureFaceAcross"), NumFaces, GFeatureFaceBatch, [&](int32 Face)
	{
		for (int32 k = 0; k < 3; k++)
		{
			const int32 A = Mesh.Tri[3 * Face + k];
			const int32 B = Mesh.Tri[3 * Face + (k + 1) % 3];
			int32 Across = -1;
			for (int32 i = Out.VertexStart[A]; i < Out.VertexStart[A + 1] && Across < 0; i++)
			{
				const int32 Other = Out.VertexFaces[i];
				if (Other != Face && (Mesh.Tri[3 * Other] == B || Mesh.Tri[3 * Other + 1] == B || Mesh.Tri[3 * Other + 2] == B))
				{
					Across = Other;
				}
			}

			Out.FaceAcross[3 * Face + k] = Across;
			EdgeBoundary[3 * Face + k] = Across < 0 ? 1 : 0;
		}
	});

	Out.VertexBoundary.assign(NumVerts, 0);
	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		for (int32 k = 0; k < 3; k++)
		{
			if (EdgeBoundary[3 * Face + k])
			{
				Out.VertexBoundary[Mesh.Tri[3 * Face + k]] = 1;
				Out.VertexBoundary[Mesh.Tri[3 * Face + (k + 1) % 3]] = 1;
			}
		}
	}

	// Components over vertices
	std::vector<int32> Parent(NumVerts);
	for (int32 Vert = 0; Vert < NumVerts; Vert++)
	{
		Parent[Vert] = Vert;
	}

	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		for (int32 k = 1; k < 3; k++)
		{
			const int32 RootA = FeatureFindRoot(Parent, Mesh.Tri[3 * Face]);
			const int32 RootB = FeatureFindRoot(Parent, Mesh.Tri[3 * Face + k]);
			if (RootA != RootB)
			{
				Parent[RootB] = RootA;
			}
		}
	}

	Out.VertexComponent.assign(NumVerts, -1);
	std::vector<int32> RootLabel(NumVerts, -1);
	Out.NumComponents = 0;
	for (int32 Vert = 0; Vert < NumVerts; Vert++)
	{
		const int32 Root = FeatureFindRoot(Parent, Vert);
		if (RootLabel[Root] < 0)
		{
			RootLabel[Root] = Out.NumComponents++;
		}

		Out.VertexComponent[Vert] = RootLabel[Root];
	}

	Out.FaceComponent.resize(NumFaces);
	ParallelFor(TEXT("FeatureFaceComponent"), NumFaces, GFeatureFaceBatch, [&](int32 Face)
	{
		Out.FaceComponent[Face] = Out.VertexComponent[Mesh.Tri[3 * Face]];
	});
}

void JOULE::BuildFeatureFaceGeom(const FFeatureMesh& Mesh, std::vector<FFeatureFaceGeom>& Out)
{
	const int32 NumFaces = Mesh.NumFaces();
	Out.resize(NumFaces);
	ParallelFor(TEXT("FeatureFaceGeom"), NumFaces, GFeatureFaceBatch, [&](int32 Face)
	{
		const Vec3& A = Mesh.Pos[Mesh.Tri[3 * Face]];
		const Vec3 N = (Mesh.Pos[Mesh.Tri[3 * Face + 1]] - A).cross(Mesh.Pos[Mesh.Tri[3 * Face + 2]] - A);
		Out[Face].Area = 0.5 * N.norm();
		Out[Face].Normal = SafeNormal(N);
	});
}

void JOULE::FFeaturePartition::SiftUp(FFloodHeap& Heap, int32 Index)
{
	FFloodItem* Slots = Heap.Slots.GetData();
	FFloodFace* Face = Faces.GetData();
	const FFloodItem Item = Slots[Index];
	while (Index > 0)
	{
		const int32 Parent = (Index - 1) >> 1;
		if (!(Item.Cost < Slots[Parent].Cost))
		{
			break;
		}

		Slots[Index] = Slots[Parent];
		Face[Slots[Index].Face].HeapPos = Index;
		Index = Parent;
	}

	Slots[Index] = Item;
	Face[Item.Face].HeapPos = Index;
}

void JOULE::FFeaturePartition::SiftDown(FFloodHeap& Heap, int32 Index)
{
	FFloodItem* Slots = Heap.Slots.GetData();
	FFloodFace* Face = Faces.GetData();
	const int32 Count = Heap.Slots.Num();
	const FFloodItem Item = Slots[Index];
	for (;;)
	{
		int32 Child = 2 * Index + 1;
		if (Child >= Count)
		{
			break;
		}

		Child += Child + 1 < Count && Slots[Child + 1].Cost < Slots[Child].Cost ? 1 : 0;
		if (!(Slots[Child].Cost < Item.Cost))
		{
			break;
		}

		Slots[Index] = Slots[Child];
		Face[Slots[Index].Face].HeapPos = Index;
		Index = Child;
	}

	Slots[Index] = Item;
	Face[Item.Face].HeapPos = Index;
}

void JOULE::FFeaturePartition::Offer(FFloodHeap& Heap, int32 Face, int32 Region)
{
	FFloodFace& F = Faces[Face];
	const double Cost = F.Area * (F.Normal - Proxy[Region]).squaredNorm();
	if (!(Cost < F.BestCost))
	{
		return;
	}

	F.BestCost = Cost;
	const int32 Pos = F.HeapPos;
	if (Pos >= 0)
	{
		Heap.Slots[Pos].Cost = Cost;
		Heap.Slots[Pos].Region = Region;
		SiftUp(Heap, Pos);

		return;
	}

	Heap.Slots.Add({Cost, Face, Region});
	SiftUp(Heap, Heap.Slots.Num() - 1);
}

void JOULE::FFeaturePartition::Flood(FFloodHeap& Heap, const int32* SeedRegions, int32 NumSeedRegions)
{
	FFloodFace* Face = Faces.GetData();
	Heap.Slots.Reset();

	for (int32 i = 0; i < NumSeedRegions; i++)
	{
		const int32 Region = SeedRegions[i];
		const FFloodFace& Seed = Face[Seeds[Region]];
		for (int32 k = 0; k < 3; k++)
		{
			const int32 Nbr = Seed.Across[k];
			if (Nbr >= 0 && Face[Nbr].Label < 0)
			{
				Offer(Heap, Nbr, Region);
			}
		}
	}

	Drain(Heap);
}

void JOULE::FFeaturePartition::Drain(FFloodHeap& Heap)
{
	FFloodFace* Face = Faces.GetData();
	while (Heap.Slots.Num() > 0)
	{
		const FFloodItem Top = Heap.Slots[0];
		const FFloodItem Last = Heap.Slots.Last();
		Heap.Slots.Pop(EAllowShrinking::No);
		FFloodFace& Popped = Face[Top.Face];
		Popped.HeapPos = -1;

		// Neighbour records load while the heap settles
		for (int32 k = 0; k < 3; k++)
		{
			FPlatformMisc::Prefetch(Face + std::max(Popped.Across[k], 0));
		}

		if (Heap.Slots.Num() > 0)
		{
			Heap.Slots[0] = Last;
			SiftDown(Heap, 0);
			FPlatformMisc::Prefetch(Face + Heap.Slots[0].Face);
		}

		Popped.Label = Top.Region;
		for (int32 k = 0; k < 3; k++)
		{
			const int32 Nbr = Popped.Across[k];
			if (Nbr >= 0 && Face[Nbr].Label < 0)
			{
				Offer(Heap, Nbr, Top.Region);
			}
		}
	}
}

int32 JOULE::FFeaturePartition::Grow(int32 NumSeeds, FFeaturePartitionTiming& Timing)
{
	const double Start = FPlatformTime::Seconds();

	ParallelFor(TEXT("FeatureOpenFaces"), Mesh->NumFaces(), GFeatureFaceBatch, [this](int32 Face)
	{
		FeatureOpenFace(Faces[Face]);
	});

	ActiveRegions.resize(NumSeeds);
	std::iota(ActiveRegions.begin(), ActiveRegions.end(), 0);

	return GrowActive(NumSeeds, EFeatureGrowScope::Full, Start, Timing);
}

int32 JOULE::FFeaturePartition::GrowDirty(int32 NumSeeds, FFeaturePartitionTiming& Timing)
{
	const double Start = FPlatformTime::Seconds();
	const int32 NumOld = static_cast<int32>(RegionDirty.size());

	ActiveRegions.clear();
	for (int32 Region = 0; Region < NumOld; Region++)
	{
		if (RegionDirty[Region])
		{
			ActiveRegions.push_back(Region);
		}
	}

	const int32 NumDirty = static_cast<int32>(ActiveRegions.size());
	for (int32 Region = NumOld; Region < NumSeeds; Region++)
	{
		ActiveRegions.push_back(Region);
	}

	// Unlabel the dirty regions, everything else stays as a wall
	OpenFaces.clear();
	for (int32 Index = 0; Index < NumDirty; Index++)
	{
		const int32 Region = ActiveRegions[Index];
		OpenFaces.insert(OpenFaces.end(), RegionFaces.begin() + RegionStart[Region], RegionFaces.begin() + RegionEnd[Region]);
	}

	std::sort(OpenFaces.begin(), OpenFaces.end());
	for (int32 Face : OpenFaces)
	{
		FeatureOpenFace(Faces[Face]);
	}

	return GrowActive(NumSeeds, EFeatureGrowScope::Dirty, Start, Timing);
}

int32 JOULE::FFeaturePartition::GrowActive(int32 NumSeeds, EFeatureGrowScope Scope, double Start, FFeaturePartitionTiming& Timing)
{
	const int32 NumComponents = Adj->NumComponents;
	const int32 NumActive = static_cast<int32>(ActiveRegions.size());
	Proxy.resize(NumSeeds);

	for (int32 Region : ActiveRegions)
	{
		Faces[Seeds[Region]].Label = Region;
	}

	// Active seeds by component
	ComponentSeedStart.assign(NumComponents + 1, 0);
	for (int32 Region : ActiveRegions)
	{
		ComponentSeedStart[Adj->FaceComponent[Seeds[Region]] + 1]++;
	}

	for (int32 Component = 0; Component < NumComponents; Component++)
	{
		ComponentSeedStart[Component + 1] += ComponentSeedStart[Component];
	}

	ComponentCursor.assign(ComponentSeedStart.begin(), ComponentSeedStart.end() - 1);
	SeedByComponent.resize(NumActive);
	for (int32 Region : ActiveRegions)
	{
		SeedByComponent[ComponentCursor[Adj->FaceComponent[Seeds[Region]]]++] = Region;
	}

	ActiveComponents.clear();
	for (int32 Component = 0; Component < NumComponents; Component++)
	{
		if (ComponentSeedStart[Component + 1] > ComponentSeedStart[Component])
		{
			ActiveComponents.push_back(Component);
		}
	}

	ParallelForWithTaskContext(Heaps, static_cast<int32>(ActiveComponents.size()), [this](FFloodHeap& Heap, int32 Index)
	{
		const int32 Component = ActiveComponents[Index];
		Flood(Heap, &SeedByComponent[ComponentSeedStart[Component]], ComponentSeedStart[Component + 1] - ComponentSeedStart[Component]);
	}, EParallelForFlags::Unbalanced);

	return FinishGrow(NumSeeds, Scope, Start, Timing);
}

int32 JOULE::FFeaturePartition::FinishGrow(int32 NumSeeds, EFeatureGrowScope Scope, double Start, FFeaturePartitionTiming& Timing)
{
	Timing.FloodSeconds += FPlatformTime::Seconds() - Start;
	Timing.NumFloods++;

	// Only the opened faces can have changed in a dirty grow; leftover regions join the active set
	int32 Count = NumSeeds;
	switch (Scope)
	{
	case EFeatureGrowScope::Dirty:
		LabelLeftoversOpen(Count);
		for (int32 Face : OpenFaces)
		{
			Label[Face] = Faces[Face].Label;
		}

		for (int32 Region = NumSeeds; Region < Count; Region++)
		{
			ActiveRegions.push_back(Region);
		}

		BuildRegionCsrOpen(Count);
		break;
	default:
		LabelLeftovers(Count);
		ParallelFor(TEXT("FeaturePublishLabels"), Mesh->NumFaces(), GFeatureFaceBatch, [this](int32 Face)
		{
			Label[Face] = Faces[Face].Label;
		});

		BuildRegionCsr(Count);
		break;
	}

	RegionDirty.resize(Count, 1);

	return Count;
}

void JOULE::FFeaturePartition::MarkDirtyNeighbors()
{
	const int32 Count = static_cast<int32>(RegionDirty.size());
	for (int32 Ring = 0; Ring < GFeatureDirtyRings; Ring++)
	{
		RegionDirtyNext = RegionDirty;
		for (int32 Region = 0; Region < Count; Region++)
		{
			if (!RegionDirty[Region])
			{
				continue;
			}

			for (int32 i = RegionStart[Region]; i < RegionEnd[Region]; i++)
			{
				const FFloodFace& F = Faces[RegionFaces[i]];
				for (int32 k = 0; k < 3; k++)
				{
					const int32 Nbr = F.Across[k];
					if (Nbr >= 0)
					{
						RegionDirtyNext[Faces[Nbr].Label] = 1;
					}
				}
			}
		}

		RegionDirty.swap(RegionDirtyNext);
	}
}

void JOULE::FFeaturePartition::LabelLeftovers(int32& Count)
{
	const int32 NumFaces = Mesh->NumFaces();

	for (int32 First = 0; First < NumFaces; First++)
	{
		if (Faces[First].Label < 0)
		{
			LabelLeftoverComponent(First, Count);
			Count++;
		}
	}
}

void JOULE::FFeaturePartition::LabelLeftoversOpen(int32& Count)
{
	for (int32 First : OpenFaces)
	{
		if (Faces[First].Label < 0)
		{
			LabelLeftoverComponent(First, Count);
			Count++;
		}
	}
}

void JOULE::FFeaturePartition::LabelLeftoverComponent(int32 First, int32 Count)
{
	FFloodFace* Face = Faces.GetData();
	Vec3 Sum = Vec3::Zero();
	Stack.clear();
	Stack.push_back(First);
	Face[First].Label = Count;
	while (!Stack.empty())
	{
		const FFloodFace& Cur = Face[Stack.back()];
		Stack.pop_back();
		Sum += Cur.Area * Cur.Normal;
		for (int32 k = 0; k < 3; k++)
		{
			const int32 Nbr = Cur.Across[k];
			if (Nbr >= 0 && Face[Nbr].Label < 0)
			{
				Face[Nbr].Label = Count;
				Stack.push_back(Nbr);
			}
		}
	}

	Proxy.push_back(SafeNormal(Sum));
}

void JOULE::FFeaturePartition::BuildRegionCsrOpen(int32 Count)
{
	RegionStart.resize(Count + 1);
	RegionEnd.resize(Count);
	ChunkCount.assign(Count, 0);
	for (int32 Face : OpenFaces)
	{
		ChunkCount[Label[Face]]++;
	}

	// Active regions get fresh ranges at the tail, ascending within each region
	int32 Tail = static_cast<int32>(RegionFaces.size());
	for (int32 Region : ActiveRegions)
	{
		RegionStart[Region] = Tail;
		Tail += ChunkCount[Region];
		RegionEnd[Region] = Tail;
		ChunkCount[Region] = RegionStart[Region];
	}

	RegionFaces.resize(Tail);
	for (int32 Face : OpenFaces)
	{
		RegionFaces[ChunkCount[Label[Face]]++] = Face;
	}
}

void JOULE::FFeaturePartition::BuildRegionCsr(int32 Count)
{
	const int32 NumFaces = Mesh->NumFaces();
	const int32 NumSlices = std::clamp((NumFaces + GFeatureChunkFaces - 1) / GFeatureChunkFaces, 1, GFeatureMaxChunks);
	const int32 SliceSize = (NumFaces + NumSlices - 1) / NumSlices;

	ChunkCount.assign(static_cast<size_t>(NumSlices) * Count, 0);
	ParallelFor(NumSlices, [&](int32 Slice)
	{
		int32* Hist = &ChunkCount[static_cast<size_t>(Slice) * Count];
		const int32 End = std::min(NumFaces, (Slice + 1) * SliceSize);
		for (int32 Face = Slice * SliceSize; Face < End; Face++)
		{
			Hist[Label[Face]]++;
		}
	});

	RegionStart.resize(Count + 1);
	RegionStart[0] = 0;
	int32 Running = 0;
	for (int32 Region = 0; Region < Count; Region++)
	{
		for (int32 Slice = 0; Slice < NumSlices; Slice++)
		{
			int32& Slot = ChunkCount[static_cast<size_t>(Slice) * Count + Region];
			const int32 Num = Slot;
			Slot = Running;
			Running += Num;
		}

		RegionStart[Region + 1] = Running;
	}

	RegionEnd.assign(RegionStart.begin() + 1, RegionStart.end());
	ParallelFor(NumSlices, [&](int32 Slice)
	{
		int32* Cursor = &ChunkCount[static_cast<size_t>(Slice) * Count];
		const int32 End = std::min(NumFaces, (Slice + 1) * SliceSize);
		for (int32 Face = Slice * SliceSize; Face < End; Face++)
		{
			RegionFaces[Cursor[Label[Face]]++] = Face;
		}
	});
}

JOULE::Vec3 JOULE::FFeaturePartition::RegionFit(int32 Region) const
{
	Vec3 Sum = Vec3::Zero();
	for (int32 i = RegionStart[Region]; i < RegionEnd[Region]; i++)
	{
		const FFloodFace& F = Faces[RegionFaces[i]];
		Sum += F.Area * F.Normal;
	}

	return SafeNormal(Sum);
}

void JOULE::FFeaturePartition::Fit(int32 Count)
{
	ParallelFor(Count, [this](int32 Region)
	{
		Proxy[Region] = RegionFit(Region);
	}, EParallelForFlags::Unbalanced);

	ComputeError();
}

void JOULE::FFeaturePartition::FitActive()
{
	ParallelFor(static_cast<int32>(ActiveRegions.size()), [this](int32 Index)
	{
		Proxy[ActiveRegions[Index]] = RegionFit(ActiveRegions[Index]);
	}, EParallelForFlags::Unbalanced);

	ComputeErrorOpen();
}

void JOULE::FFeaturePartition::ComputeError()
{
	ParallelFor(TEXT("FeatureL21Error"), Mesh->NumFaces(), GFeatureFaceBatch, [this](int32 Face)
	{
		const FFloodFace& F = Faces[Face];
		Err[Face] = F.Area * (F.Normal - Proxy[Label[Face]]).squaredNorm();
	});
}

void JOULE::FFeaturePartition::ComputeErrorOpen()
{
	ParallelFor(TEXT("FeatureL21ErrorOpen"), static_cast<int32>(OpenFaces.size()), GFeatureFaceBatch, [this](int32 Index)
	{
		const int32 Face = OpenFaces[Index];
		const FFloodFace& F = Faces[Face];
		Err[Face] = F.Area * (F.Normal - Proxy[Label[Face]]).squaredNorm();
	});
}

int32 JOULE::FFeaturePartition::BestFace(int32 Region) const
{
	check(RegionEnd[Region] > RegionStart[Region]);
	int32 Best = RegionFaces[RegionStart[Region]];
	for (int32 i = RegionStart[Region] + 1; i < RegionEnd[Region]; i++)
	{
		if (Err[RegionFaces[i]] < Err[Best])
		{
			Best = RegionFaces[i];
		}
	}

	return Best;
}

void JOULE::FFeaturePartition::SeedsFromLabels(int32 Count, std::vector<int32>& OutSeeds)
{
	OutSeeds.resize(Count);
	ParallelFor(Count, [&](int32 Region)
	{
		OutSeeds[Region] = BestFace(Region);
	}, EParallelForFlags::Unbalanced);
}

void JOULE::FFeaturePartition::SeedsFromLabelsActive(std::vector<int32>& OutSeeds)
{
	OutSeeds.resize(RegionEnd.size());
	ParallelFor(static_cast<int32>(ActiveRegions.size()), [&](int32 Index)
	{
		OutSeeds[ActiveRegions[Index]] = BestFace(ActiveRegions[Index]);
	}, EParallelForFlags::Unbalanced);
}

void JOULE::FFeaturePartition::RegionTotals(int32 Count, std::vector<double>& OutTotal) const
{
	OutTotal.resize(Count);
	ParallelFor(Count, [&](int32 Region)
	{
		double Sum = 0.0;
		for (int32 i = RegionStart[Region]; i < RegionEnd[Region]; i++)
		{
			Sum += Err[RegionFaces[i]];
		}

		OutTotal[Region] = Sum;
	}, EParallelForFlags::Unbalanced);
}

int32 JOULE::FFeaturePartition::WorstFace(int32 Region) const
{
	if (RegionEnd[Region] - RegionStart[Region] < 2)
	{
		return -1;
	}

	int32 Worst = RegionFaces[RegionStart[Region]];
	for (int32 i = RegionStart[Region] + 1; i < RegionEnd[Region]; i++)
	{
		if (Err[RegionFaces[i]] > Err[Worst])
		{
			Worst = RegionFaces[i];
		}
	}

	return Worst;
}

double JOULE::FFeaturePartition::RegionSpread(FFeatureRegionScratch& S, int32 Region) const
{
	const int32 Begin = RegionStart[Region];
	const int32 Num = RegionEnd[Region] - Begin;
	if (Num == 0)
	{
		return 0.0;
	}

	S.Values.resize(Num);
	for (int32 i = 0; i < Num; i++)
	{
		const double Dot = std::clamp(Faces[RegionFaces[Begin + i]].Normal.dot(Proxy[Region]), -1.0, 1.0);
		S.Values[i] = std::acos(Dot) * GFeatureRadToDeg;
	}

	const double Index = GFeatureSpreadPercentile * (Num - 1);
	const int32 Lo = static_cast<int32>(Index);
	const double Frac = Index - Lo;
	std::nth_element(S.Values.begin(), S.Values.begin() + Lo, S.Values.end());
	double Value = S.Values[Lo];
	if (Frac > 0.0 && Lo + 1 < Num)
	{
		const double Hi = *std::min_element(S.Values.begin() + Lo + 1, S.Values.end());
		Value += Frac * (Hi - Value);
	}

	return Value;
}

void JOULE::FFeaturePartition::Spread(int32 Count, std::vector<double>& OutSpread)
{
	OutSpread.resize(Count);
	ParallelForWithTaskContext(Scratch, Count, [&](FFeatureRegionScratch& S, int32 Region)
	{
		OutSpread[Region] = RegionSpread(S, Region);
	}, EParallelForFlags::Unbalanced);
}

void JOULE::FFeaturePartition::SpreadActive(std::vector<double>& OutSpread)
{
	OutSpread.resize(RegionEnd.size());
	ParallelForWithTaskContext(Scratch, static_cast<int32>(ActiveRegions.size()), [&](FFeatureRegionScratch& S, int32 Index)
	{
		OutSpread[ActiveRegions[Index]] = RegionSpread(S, ActiveRegions[Index]);
	}, EParallelForFlags::Unbalanced);
}

double JOULE::FFeaturePartition::TotalError() const
{
	double Sum = 0.0;
	for (double E : Err)
	{
		Sum += E;
	}

	return Sum;
}

void JOULE::FFeaturePartition::Init()
{
	const int32 NumFaces = Mesh->NumFaces();

	Label.assign(NumFaces, -1);
	Err.assign(NumFaces, 0.0);
	RegionFaces.resize(NumFaces);
	Faces.SetNumUninitialized(NumFaces);
	ParallelFor(TEXT("FeatureFloodFaces"), NumFaces, GFeatureFaceBatch, [this](int32 Face)
	{
		FFloodFace& F = Faces[Face];
		for (int32 k = 0; k < 3; k++)
		{
			F.Across[k] = Adj->FaceAcross[3 * Face + k];
		}

		F.Normal = (*Geom)[Face].Normal;
		F.Area = (*Geom)[Face].Area;
		FeatureOpenFace(F);
	});
}

void JOULE::FFeaturePartition::Run(const FFeaturePartitionParams& Params, FFeaturePartitionTiming& Timing)
{
	const int32 NumFaces = Mesh->NumFaces();
	const double T0 = FPlatformTime::Seconds();
	Init();

	const int32 Target = std::min(Params.NumRegions, NumFaces);
	int32 Cur = std::min(std::max(GFeatureMinInitialSeeds, Target / std::max(Params.InitialSeedDiv, 1)), NumFaces);

	// Random initial seeds
	std::vector<int32> Pool(NumFaces);
	std::iota(Pool.begin(), Pool.end(), 0);
	uint64 State = Params.RandomSeed;
	Seeds.resize(Cur);
	Proxy.resize(Cur);
	for (int32 i = 0; i < Cur; i++)
	{
		const int32 j = i + static_cast<int32>(FeatureSplitMix64(State) % static_cast<uint64>(NumFaces - i));
		std::swap(Pool[i], Pool[j]);
		Seeds[i] = Pool[i];
		Proxy[i] = Faces[Seeds[i]].Normal;
	}

	Cur = Grow(Cur, Timing);
	Fit(Cur);

	// Seed insertion into the worst regions until the target
	while (Cur < Target)
	{
		for (int32 Pass = 0; Pass < Params.GrowsPerRefine; Pass++)
		{
			SeedsFromLabels(Cur, Seeds);
			Cur = Grow(Cur, Timing);
			Fit(Cur);
		}

		SeedsFromLabels(Cur, NextSeeds);
		RegionTotals(Cur, Total);
		const int32 Add = std::min(Target - Cur, std::max(1, static_cast<int32>(Params.SeedGrowth * Cur)));
		Order.resize(Cur);
		std::iota(Order.begin(), Order.end(), 0);
		std::partial_sort(Order.begin(), Order.begin() + Add, Order.end(), [this](int32 A, int32 B)
		{
			return Total[A] != Total[B] ? Total[A] > Total[B] : A < B;
		});

		Seeds.swap(NextSeeds);
		int32 Added = 0;
		for (int32 i = 0; i < Add; i++)
		{
			const int32 Face = WorstFace(Order[i]);
			if (Face >= 0 && Face != Seeds[Order[i]])
			{
				Seeds.push_back(Face);
				Proxy.push_back(Faces[Face].Normal);
				Added++;
			}
		}

		if (Added == 0)
		{
			break;
		}

		Cur = Grow(Cur + Added, Timing);
		Fit(Cur);
	}

	Timing.SeedSeconds = FPlatformTime::Seconds() - T0;
	Finish(Params, Cur, T0, Timing);
}

void JOULE::FFeaturePartition::RunRefine(const FFeaturePartitionParams& Params, const std::vector<int32>& InitialSeeds, FFeaturePartitionTiming& Timing)
{
	const double T0 = FPlatformTime::Seconds();
	Init();

	Seeds = InitialSeeds;
	Proxy.resize(Seeds.size());
	for (size_t i = 0; i < Seeds.size(); i++)
	{
		Proxy[i] = Faces[Seeds[i]].Normal;
	}

	const int32 Cur = Grow(static_cast<int32>(Seeds.size()), Timing);
	Fit(Cur);
	Timing.SeedSeconds = FPlatformTime::Seconds() - T0;
	Finish(Params, Cur, T0, Timing);
}

void JOULE::FFeaturePartition::Finish(const FFeaturePartitionParams& Params, int32 Cur, double T0, FFeaturePartitionTiming& Timing)
{
	const double T1 = FPlatformTime::Seconds();

	// Lloyd refinement, stopped once a step gains less than the tolerance
	int32 NumIters = 0;
	double PrevError = TotalError();
	double Error = PrevError;
	while (NumIters < Params.NumIters)
	{
		SeedsFromLabels(Cur, Seeds);
		Cur = Grow(Cur, Timing);
		Fit(Cur);
		NumIters++;

		PrevError = Error;
		Error = TotalError();
		if (Params.bVerbose)
		{
			JOULE_LOG(Display, Reduce, "Feature lloyd %d: %d regions, L21 %.4g (%+.2f%%) (%.2fs)",
				NumIters, Cur, Error, GFeaturePercent * (Error - PrevError) / PrevError, FPlatformTime::Seconds() - T0);
		}

		if (Params.LloydTol > 0.0 && PrevError - Error < Params.LloydTol * PrevError)
		{
			break;
		}
	}

	const double T2 = FPlatformTime::Seconds();
	Timing.LloydSeconds = T2 - T1;
	Timing.NumLloydIters = NumIters;

	// Split every region over the spread cap at its worst face until none is; only the split regions and
	// their neighbours are re-flooded, the rest of the partition stands
	int32 Rounds = 0;
	int32 NumSplits = 0;
	if (Params.MaxSpreadDeg > 0.0)
	{
		Spread(Cur, SpreadDeg);
		SeedsFromLabels(Cur, Seeds);
	}

	while (Params.MaxSpreadDeg > 0.0 && Rounds < GFeatureMaxCapRounds)
	{
		bool bAnyRough = false;
		for (int32 Region = 0; Region < Cur && !bAnyRough; Region++)
		{
			bAnyRough = SpreadDeg[Region] > Params.MaxSpreadDeg;
		}

		if (!bAnyRough)
		{
			break;
		}

		RegionDirty.assign(Cur, 0);
		int32 Added = 0;
		for (int32 Region = 0; Region < Cur; Region++)
		{
			if (SpreadDeg[Region] > Params.MaxSpreadDeg)
			{
				const int32 Face = WorstFace(Region);
				if (Face >= 0 && Face != Seeds[Region])
				{
					Seeds.push_back(Face);
					Proxy.push_back(Faces[Face].Normal);
					RegionDirty[Region] = 1;
					Added++;
				}
			}
		}

		if (Added == 0)
		{
			break;
		}

		MarkDirtyNeighbors();
		Cur = GrowDirty(Cur + Added, Timing);
		FitActive();
		for (int32 Pass = 0; Pass < Params.GrowsPerRefine; Pass++)
		{
			SeedsFromLabelsActive(Seeds);
			Cur = GrowDirty(Cur, Timing);
			FitActive();
		}

		SpreadActive(SpreadDeg);
		SeedsFromLabelsActive(Seeds);
		Rounds++;
		NumSplits += Added;
	}

	Timing.CapSeconds = FPlatformTime::Seconds() - T2;
	Timing.NumCapRounds = Rounds;
	NumRegions = Cur;
	ComputeError();

	if (Params.bVerbose)
	{
		JOULE_LOG(Display, Reduce, "Feature partition: %d regions, L21 %.4g, %d cap rounds / %d splits, %d floods (%.2fs in floods, %.2fs)",
			Cur, TotalError(), Rounds, NumSplits, Timing.NumFloods, Timing.FloodSeconds, FPlatformTime::Seconds() - T0);
		LogSignature(Cur, Params.MaxSpreadDeg);
	}
}

void JOULE::FFeaturePartition::LogSignature(int32 Count, double MaxSpreadDeg)
{
	Spread(Count, SpreadDeg);
	Order.resize(Count);
	std::iota(Order.begin(), Order.end(), 0);
	std::sort(Order.begin(), Order.end(), [this](int32 A, int32 B)
	{
		return SpreadDeg[A] < SpreadDeg[B];
	});

	double SpreadSum = 0.0;
	int32 NumRough = 0;
	for (int32 Region = 0; Region < Count; Region++)
	{
		SpreadSum += SpreadDeg[Region];
		NumRough += SpreadDeg[Region] > MaxSpreadDeg ? 1 : 0;
	}

	Total.resize(Count);
	for (int32 Region = 0; Region < Count; Region++)
	{
		Total[Region] = RegionEnd[Region] - RegionStart[Region];
	}

	std::sort(Total.begin(), Total.end());
	JOULE_LOG(Display, Reduce, "Feature signature: %d regions, L21 %.6g, spread deg mean %.3f p50 %.3f p95 %.3f max %.3f (%d over cap), faces/region p5 %g p50 %g p95 %g max %g",
		Count,
		TotalError(),
		SpreadSum / Count,
		SpreadDeg[Order[Count / 2]],
		SpreadDeg[Order[static_cast<int32>(GFeatureSpreadPercentile * (Count - 1))]],
		SpreadDeg[Order[Count - 1]],
		NumRough,
		Total[static_cast<int32>(GFeatureSizePercentileLo * (Count - 1))],
		Total[Count / 2],
		Total[static_cast<int32>(GFeatureSpreadPercentile * (Count - 1))],
		Total[Count - 1]);
}
