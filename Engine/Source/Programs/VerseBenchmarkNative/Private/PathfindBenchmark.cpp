// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Grid pathfinding used to benchmark closed-mode native code called from Verse.
//
// A* over a weighted 4-connected grid with a hand-rolled binary heap. Per-node scratch (cost,
// parent and a generation stamp marking open/closed state) is allocated once and reused by every
// query, as navigation code usually does, so each query writes into pre-existing memory.

#include "BenchmarkCommon.h"
#include "Containers/Array.h"
#include "VerseBenchmarkNative.gen.h"

namespace verse
{
namespace PathfindBench
{
using BenchmarkCommon::FRandom;

struct FHeapEntry
{
	int32 Priority;
	int32 Node;

	bool operator<(const FHeapEntry& Other) const
	{
		return Priority != Other.Priority ? Priority < Other.Priority : Node < Other.Node;
	}
};

struct FPathGrid
{
	int32 Size = 0;
	TArray<uint8> Cost;     // 0 = wall, otherwise the cost to enter the cell.
	TArray<int32> G;        // Best known cost from the start.
	TArray<int32> Parent;   // Predecessor on the best known path.
	TArray<uint32> Opened;  // == Generation when the node has been reached this query.
	TArray<uint32> Closed;  // == Generation when the node has been expanded this query.
	TArray<FHeapEntry> Heap;
	TArray<int32> Path;     // The most recent path, goal to start.
	uint32 Generation = 0;
	FRandom Random;
};

FPathGrid GPathGrid;

void HeapPush(TArray<FHeapEntry>& Heap, FHeapEntry Entry)
{
	int32 Index = Heap.Add(Entry);
	while (Index > 0)
	{
		const int32 ParentIndex = (Index - 1) / 2;
		if (!(Heap[Index] < Heap[ParentIndex]))
		{
			break;
		}
		Swap(Heap[Index], Heap[ParentIndex]);
		Index = ParentIndex;
	}
}

FHeapEntry HeapPop(TArray<FHeapEntry>& Heap)
{
	const FHeapEntry Top = Heap[0];
	Heap[0] = Heap.Last();
	Heap.Pop(EAllowShrinking::No);
	int32 Index = 0;
	for (;;)
	{
		const int32 Left = Index * 2 + 1;
		const int32 Right = Left + 1;
		int32 Smallest = Index;
		if (Left < Heap.Num() && Heap[Left] < Heap[Smallest])
		{
			Smallest = Left;
		}
		if (Right < Heap.Num() && Heap[Right] < Heap[Smallest])
		{
			Smallest = Right;
		}
		if (Smallest == Index)
		{
			break;
		}
		Swap(Heap[Index], Heap[Smallest]);
		Index = Smallest;
	}
	return Top;
}

int32 RandomOpenCell(FPathGrid& Grid)
{
	for (;;)
	{
		const int32 Node = Grid.Random.Range(Grid.Size * Grid.Size);
		if (Grid.Cost[Node] != 0)
		{
			return Node;
		}
	}
}

// Returns the path cost, or -1 if the goal is unreachable.
FORCENOINLINE int32 FindPath(FPathGrid& Grid, int32 Start, int32 Goal)
{
	const int32 Size = Grid.Size;
	const int32 GoalX = Goal % Size;
	const int32 GoalY = Goal / Size;
	auto Heuristic = [&](int32 Node) { return FMath::Abs(Node % Size - GoalX) + FMath::Abs(Node / Size - GoalY); };

	const uint32 Generation = ++Grid.Generation;
	Grid.Heap.Reset();
	Grid.G[Start] = 0;
	Grid.Parent[Start] = -1;
	Grid.Opened[Start] = Generation;
	HeapPush(Grid.Heap, {Heuristic(Start), Start});

	while (Grid.Heap.Num() > 0)
	{
		const int32 Node = HeapPop(Grid.Heap).Node;
		if (Grid.Closed[Node] == Generation)
		{
			continue;
		}
		Grid.Closed[Node] = Generation;
		if (Node == Goal)
		{
			Grid.Path.Reset();
			for (int32 Step = Goal; Step != -1; Step = Grid.Parent[Step])
			{
				Grid.Path.Add(Step);
			}
			return Grid.G[Goal];
		}

		const int32 X = Node % Size;
		const int32 Y = Node / Size;
		const int32 Neighbours[4] = {
			X > 0 ? Node - 1 : -1,
			X + 1 < Size ? Node + 1 : -1,
			Y > 0 ? Node - Size : -1,
			Y + 1 < Size ? Node + Size : -1,
		};
		for (int32 Next : Neighbours)
		{
			if (Next < 0 || Grid.Cost[Next] == 0 || Grid.Closed[Next] == Generation)
			{
				continue;
			}
			const int32 NewG = Grid.G[Node] + Grid.Cost[Next];
			if (Grid.Opened[Next] != Generation || NewG < Grid.G[Next])
			{
				Grid.Opened[Next] = Generation;
				Grid.G[Next] = NewG;
				Grid.Parent[Next] = Node;
				HeapPush(Grid.Heap, {NewG + Heuristic(Next), Next});
			}
		}
	}
	return -1;
}
} // namespace PathfindBench

using namespace PathfindBench;

void Benchmarks::BenchPathReset(int64 Seed, int64 GridSize)
{
	FPathGrid& Grid = GPathGrid;
	Grid.Size = static_cast<int32>(FMath::Clamp<int64>(GridSize, 4, 2048));
	const int32 NodeCount = Grid.Size * Grid.Size;
	Grid.Random.Seed(Seed);
	Grid.Generation = 0;
	Grid.Cost.SetNumUninitialized(NodeCount);
	Grid.G.SetNumZeroed(NodeCount);
	Grid.Parent.SetNumZeroed(NodeCount);
	Grid.Opened.SetNumZeroed(NodeCount);
	Grid.Closed.SetNumZeroed(NodeCount);
	Grid.Heap.Reset();
	Grid.Path.Reset();

	// Mostly open terrain of varying cost, with scattered walls and some horizontal wall runs.
	for (int32 Node = 0; Node < NodeCount; ++Node)
	{
		const int32 Roll = Grid.Random.Range(100);
		Grid.Cost[Node] = Roll < 18 ? 0 : static_cast<uint8>(1 + Roll % 5);
	}
	for (int32 Run = 0; Run < Grid.Size / 4; ++Run)
	{
		const int32 Y = Grid.Random.Range(Grid.Size);
		const int32 X0 = Grid.Random.Range(Grid.Size);
		const int32 Length = Grid.Random.Between(Grid.Size / 8, Grid.Size / 2);
		for (int32 X = X0; X < FMath::Min(X0 + Length, Grid.Size); ++X)
		{
			Grid.Cost[Y * Grid.Size + X] = 0;
		}
	}
}

int64 Benchmarks::BenchPathQueries(int64 QueryCount)
{
	FPathGrid& Grid = GPathGrid;
	if (Grid.Size == 0)
	{
		return 0;
	}
	int64 Total = 0;
	for (int64 Query = 0; Query < QueryCount; ++Query)
	{
		const int32 Start = RandomOpenCell(Grid);
		const int32 Goal = RandomOpenCell(Grid);
		Total += FindPath(Grid, Start, Goal);
	}
	return Total;
}
} // namespace verse
