// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A crowd-steering simulation used to benchmark closed-mode native code called from Verse.
//
// Each step rebuilds a uniform-grid bucket index of every agent (a counting sort into persistent
// scratch arrays, as performance-minded engine code does), then each agent queries the 3x3
// neighbouring cells to compute separation and cohesion steering, and finally integrates.
// All scratch storage is reused across calls, so its writes target pre-existing memory.

#include "BenchmarkCommon.h"
#include "Containers/Array.h"
#include "VerseBenchmarkNative.gen.h"

namespace verse
{
namespace CrowdBench
{
using BenchmarkCommon::FChecksum;
using BenchmarkCommon::FRandom;

// Positions are in 1/256 fixed point.
constexpr int32 CellShift = 6 + 8; // 64-unit cells.
constexpr int32 GridDim = 64;      // 64x64 cells => 4096 x 4096 world.
constexpr int32 WorldExtent = GridDim << CellShift;
constexpr int32 NeighbourRadius = 48 << 8;
constexpr int32 SeparationRadius = 16 << 8;
constexpr int32 MaxSpeed = 384;

struct FAgent
{
	int32 X;
	int32 Y;
	int32 VX;
	int32 VY;
	int32 GoalX;
	int32 GoalY;
	int32 Neighbours;
	int32 Arrivals;
};

struct FCrowd
{
	TArray<FAgent> Agents;
	TArray<int32> CellStart;  // GridDim * GridDim + 1 prefix sums.
	TArray<int32> CellCursor; // Insertion cursor per cell.
	TArray<int32> Sorted;     // Agent indices bucketed by cell.
	TArray<int32> NextVX;
	TArray<int32> NextVY;
	FRandom Random;
	int64 Steps = 0;
};

FCrowd GCrowd;

int32 CellOf(const FAgent& Agent)
{
	const int32 CX = FMath::Clamp(Agent.X >> CellShift, 0, GridDim - 1);
	const int32 CY = FMath::Clamp(Agent.Y >> CellShift, 0, GridDim - 1);
	return CY * GridDim + CX;
}

FORCENOINLINE void BuildGrid(FCrowd& Crowd)
{
	const int32 CellCount = GridDim * GridDim;
	for (int32 Cell = 0; Cell <= CellCount; ++Cell)
	{
		Crowd.CellStart[Cell] = 0;
	}
	for (const FAgent& Agent : Crowd.Agents)
	{
		++Crowd.CellStart[CellOf(Agent) + 1];
	}
	for (int32 Cell = 0; Cell < CellCount; ++Cell)
	{
		Crowd.CellStart[Cell + 1] += Crowd.CellStart[Cell];
		Crowd.CellCursor[Cell] = Crowd.CellStart[Cell];
	}
	for (int32 Index = 0; Index < Crowd.Agents.Num(); ++Index)
	{
		Crowd.Sorted[Crowd.CellCursor[CellOf(Crowd.Agents[Index])]++] = Index;
	}
}

FORCENOINLINE void SteerAgent(FCrowd& Crowd, int32 Index)
{
	FAgent& Agent = Crowd.Agents[Index];
	const int32 CX = FMath::Clamp(Agent.X >> CellShift, 0, GridDim - 1);
	const int32 CY = FMath::Clamp(Agent.Y >> CellShift, 0, GridDim - 1);

	int64 SepX = 0;
	int64 SepY = 0;
	int64 SumX = 0;
	int64 SumY = 0;
	int32 Count = 0;
	for (int32 Y = FMath::Max(CY - 1, 0); Y <= FMath::Min(CY + 1, GridDim - 1); ++Y)
	{
		for (int32 X = FMath::Max(CX - 1, 0); X <= FMath::Min(CX + 1, GridDim - 1); ++X)
		{
			const int32 Cell = Y * GridDim + X;
			for (int32 Slot = Crowd.CellStart[Cell]; Slot < Crowd.CellStart[Cell + 1]; ++Slot)
			{
				const int32 Other = Crowd.Sorted[Slot];
				if (Other == Index)
				{
					continue;
				}
				const FAgent& Neighbour = Crowd.Agents[Other];
				const int32 DX = Neighbour.X - Agent.X;
				const int32 DY = Neighbour.Y - Agent.Y;
				if (FMath::Abs(DX) > NeighbourRadius || FMath::Abs(DY) > NeighbourRadius)
				{
					continue;
				}
				++Count;
				SumX += Neighbour.X;
				SumY += Neighbour.Y;
				if (FMath::Abs(DX) < SeparationRadius && FMath::Abs(DY) < SeparationRadius)
				{
					SepX -= DX;
					SepY -= DY;
				}
			}
		}
	}

	// Seek the goal, push away from close neighbours, drift toward the local centre.
	int64 AX = (Agent.GoalX - Agent.X) >> 6;
	int64 AY = (Agent.GoalY - Agent.Y) >> 6;
	AX += SepX >> 2;
	AY += SepY >> 2;
	if (Count > 0)
	{
		AX += (SumX / Count - Agent.X) >> 5;
		AY += (SumY / Count - Agent.Y) >> 5;
	}
	Agent.Neighbours = Count;
	Crowd.NextVX[Index] = FMath::Clamp(static_cast<int32>(Agent.VX + (AX >> 3)), -MaxSpeed, MaxSpeed);
	Crowd.NextVY[Index] = FMath::Clamp(static_cast<int32>(Agent.VY + (AY >> 3)), -MaxSpeed, MaxSpeed);
}

FORCENOINLINE void IntegrateAgent(FCrowd& Crowd, int32 Index)
{
	FAgent& Agent = Crowd.Agents[Index];
	Agent.VX = Crowd.NextVX[Index];
	Agent.VY = Crowd.NextVY[Index];
	Agent.X = FMath::Clamp(Agent.X + Agent.VX, 0, WorldExtent - 1);
	Agent.Y = FMath::Clamp(Agent.Y + Agent.VY, 0, WorldExtent - 1);
	if (FMath::Abs(Agent.GoalX - Agent.X) < (32 << 8) && FMath::Abs(Agent.GoalY - Agent.Y) < (32 << 8))
	{
		++Agent.Arrivals;
		Agent.GoalX = Crowd.Random.Range(WorldExtent);
		Agent.GoalY = Crowd.Random.Range(WorldExtent);
	}
}
} // namespace CrowdBench

using namespace CrowdBench;

void Benchmarks::BenchCrowdReset(int64 Seed, int64 AgentCount)
{
	FCrowd& Crowd = GCrowd;
	const int32 Count = static_cast<int32>(FMath::Clamp<int64>(AgentCount, 1, 1 << 20));
	Crowd.Random.Seed(Seed);
	Crowd.Steps = 0;
	Crowd.Agents.SetNumUninitialized(Count);
	Crowd.Sorted.SetNumZeroed(Count);
	Crowd.NextVX.SetNumZeroed(Count);
	Crowd.NextVY.SetNumZeroed(Count);
	Crowd.CellStart.SetNumZeroed(GridDim * GridDim + 1);
	Crowd.CellCursor.SetNumZeroed(GridDim * GridDim);

	// Agents start in a few clusters so that neighbourhoods are dense.
	for (FAgent& Agent : Crowd.Agents)
	{
		const int32 Cluster = Crowd.Random.Range(8);
		const int32 CentreX = (Cluster % 4) * (WorldExtent / 4) + WorldExtent / 8;
		const int32 CentreY = (Cluster / 4) * (WorldExtent / 2) + WorldExtent / 4;
		Agent.X = FMath::Clamp(CentreX + Crowd.Random.Between(-(256 << 8), 256 << 8), 0, WorldExtent - 1);
		Agent.Y = FMath::Clamp(CentreY + Crowd.Random.Between(-(256 << 8), 256 << 8), 0, WorldExtent - 1);
		Agent.VX = 0;
		Agent.VY = 0;
		Agent.GoalX = Crowd.Random.Range(WorldExtent);
		Agent.GoalY = Crowd.Random.Range(WorldExtent);
		Agent.Neighbours = 0;
		Agent.Arrivals = 0;
	}
}

void Benchmarks::BenchCrowdStep(int64 Steps)
{
	FCrowd& Crowd = GCrowd;
	for (int64 Step = 0; Step < Steps; ++Step)
	{
		BuildGrid(Crowd);
		for (int32 Index = 0; Index < Crowd.Agents.Num(); ++Index)
		{
			SteerAgent(Crowd, Index);
		}
		for (int32 Index = 0; Index < Crowd.Agents.Num(); ++Index)
		{
			IntegrateAgent(Crowd, Index);
		}
		++Crowd.Steps;
	}
}

int64 Benchmarks::BenchCrowdChecksum()
{
	FChecksum Checksum;
	Checksum.Add(GCrowd.Steps);
	for (const FAgent& Agent : GCrowd.Agents)
	{
		Checksum.Add(Agent.X);
		Checksum.Add(Agent.Y);
		Checksum.Add(Agent.VX);
		Checksum.Add(Agent.VY);
		Checksum.Add(Agent.Neighbours);
		Checksum.Add(Agent.Arrivals);
	}
	return Checksum.Get();
}
} // namespace verse
