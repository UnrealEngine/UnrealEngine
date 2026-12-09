// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "HAL/Platform.h"

#include <vector>

namespace JOULE
{
	inline constexpr int32  GFeatureMortonBits     = 21;
	inline constexpr double GFeatureMortonMax      = static_cast<double>((1u << GFeatureMortonBits) - 1);
	inline constexpr int32  GFloodFaceBytes        = 64;
	inline constexpr double GFeatureLloydTolerance = 0.005;

	enum class EFeatureGrowScope : uint8
	{
		Full,
		Dirty
	};

	struct FFeatureMesh
	{
		int32 NumFaces() const
		{
			return static_cast<int32>(Tri.size() / 3);
		}

		int32 NumVerts() const
		{
			return static_cast<int32>(Pos.size());
		}

		/** Vertex positions */
		std::vector<Vec3> Pos;

		/** Three vertex ids per face */
		std::vector<int32> Tri;
	};

	struct FFeatureFaceGeom
	{
		/** Unit normal */
		Vec3 Normal;

		/** Face area */
		double Area;
	};

	struct FFeatureAdjacency
	{
		/** Vertex -> first entry of its face list in VertexFaces */
		std::vector<int32> VertexStart;

		/** Incident faces grouped by vertex */
		std::vector<int32> VertexFaces;

		/** Face across edge k of each face */
		std::vector<int32> FaceAcross;

		/** Vertex touches a boundary edge */
		std::vector<uint8> VertexBoundary;

		/** Connected component per vertex */
		std::vector<int32> VertexComponent;

		/** Connected component per face */
		std::vector<int32> FaceComponent;

		/** Number of connected components */
		int32 NumComponents = 0;
	};

	struct FFeaturePartitionParams
	{
		/** Target region count before the spread cap */
		int32 NumRegions = 400;

		/** Lloyd iterations after seeding */
		int32 NumIters = 10;

		/** Lloyd stop threshold on the relative L21 gain per iteration */
		double LloydTol = GFeatureLloydTolerance;

		/** Max p95 normal deviation per region in degrees */
		double MaxSpreadDeg = 30.0;

		/** PRNG seed for the initial faces */
		uint64 RandomSeed = 8;

		/** Fraction of regions that receive a new seed per seeding round */
		double SeedGrowth = 0.3;

		/** Lloyd steps before each seed insertion and after each cap split */
		int32 GrowsPerRefine = 2;

		/** Target regions per initial random seed */
		int32 InitialSeedDiv = 64;

		/** Log the per-iteration lines */
		bool bVerbose = true;
	};

	struct FFeaturePartitionTiming
	{
		/** Seconds in the seed insertion rounds */
		double SeedSeconds = 0.0;

		/** Seconds in the Lloyd iterations */
		double LloydSeconds = 0.0;

		/** Lloyd iterations run */
		int32 NumLloydIters = 0;

		/** Seconds in the spread-cap rounds */
		double CapSeconds = 0.0;

		/** Seconds inside the priority floods */
		double FloodSeconds = 0.0;

		/** Number of floods */
		int32 NumFloods = 0;

		/** Number of spread-cap rounds */
		int32 NumCapRounds = 0;
	};

	struct FFloodItem
	{
		/** Offer cost */
		double Cost;

		/** Offered face */
		int32 Face;

		/** Offering region */
		int32 Region;
	};

	struct FFloodHeap
	{
		/** Best pending offer per frontier face */
		TArray<FFloodItem> Slots;
	};

	struct FFloodFace
	{
		/** Face across each edge */
		int32 Across[3];

		/** Region label */
		int32 Label;

		/** Heap slot of the pending offer */
		int32 HeapPos;

		/** Best pending offer cost */
		double BestCost;

		/** Unit normal */
		Vec3 Normal;

		/** Face area */
		double Area;
	};

	static_assert(sizeof(FFloodFace) == GFloodFaceBytes, "flood face record must be one cache line");

	struct FFeatureRegionScratch
	{
		/** Angular deviations of one region */
		std::vector<double> Values;
	};

	struct FFeaturePartition
	{
		void Run(const FFeaturePartitionParams& Params, FFeaturePartitionTiming& Timing);

		void RunRefine(const FFeaturePartitionParams& Params, const std::vector<int32>& InitialSeeds, FFeaturePartitionTiming& Timing);

		void Init();

		void Finish(const FFeaturePartitionParams& Params, int32 Cur, double T0, FFeaturePartitionTiming& Timing);

		int32 Grow(int32 NumSeeds, FFeaturePartitionTiming& Timing);

		int32 GrowDirty(int32 NumSeeds, FFeaturePartitionTiming& Timing);

		int32 GrowActive(int32 NumSeeds, EFeatureGrowScope Scope, double Start, FFeaturePartitionTiming& Timing);

		int32 FinishGrow(int32 NumSeeds, EFeatureGrowScope Scope, double Start, FFeaturePartitionTiming& Timing);

		void MarkDirtyNeighbors();

		void Flood(FFloodHeap& Heap, const int32* SeedRegions, int32 NumSeedRegions);

		void Drain(FFloodHeap& Heap);

		void Offer(FFloodHeap& Heap, int32 Face, int32 Region);

		void SiftUp(FFloodHeap& Heap, int32 Index);

		void SiftDown(FFloodHeap& Heap, int32 Index);

		void LabelLeftovers(int32& Count);

		void LabelLeftoversOpen(int32& Count);

		void LabelLeftoverComponent(int32 First, int32 Count);

		void BuildRegionCsr(int32 Count);

		void BuildRegionCsrOpen(int32 Count);

		Vec3 RegionFit(int32 Region) const;

		void Fit(int32 Count);

		void FitActive();

		void ComputeError();

		void ComputeErrorOpen();

		int32 BestFace(int32 Region) const;

		void SeedsFromLabels(int32 Count, std::vector<int32>& OutSeeds);

		void SeedsFromLabelsActive(std::vector<int32>& OutSeeds);

		void RegionTotals(int32 Count, std::vector<double>& OutTotal) const;

		int32 WorstFace(int32 Region) const;

		double RegionSpread(FFeatureRegionScratch& S, int32 Region) const;

		void Spread(int32 Count, std::vector<double>& OutSpread);

		void SpreadActive(std::vector<double>& OutSpread);

		double TotalError() const;

		void LogSignature(int32 Count, double MaxSpreadDeg);

		/** Fine mesh */
		const FFeatureMesh* Mesh = nullptr;

		/** Fine mesh adjacency */
		const FFeatureAdjacency* Adj = nullptr;

		/** Unit normal and area per face */
		const std::vector<FFeatureFaceGeom>* Geom = nullptr;

		/** Region label per face */
		std::vector<int32> Label;

		/** Proxy normal per region */
		std::vector<Vec3> Proxy;

		/** Final region count */
		int32 NumRegions = 0;

		/** Everything the flood touches per face, one cache line each */
		TArray<FFloodFace, TAlignedHeapAllocator<GFloodFaceBytes>> Faces;

		/** Seed face per region for the current flood */
		std::vector<int32> Seeds;

		/** L21 error per face under its region proxy */
		std::vector<double> Err;

		/** Region -> first entry in RegionFaces */
		std::vector<int32> RegionStart;

		/** Region -> one past its last entry in RegionFaces */
		std::vector<int32> RegionEnd;

		/** Faces grouped by region */
		std::vector<int32> RegionFaces;

		/** Faces opened by the current dirty grow, ascending */
		std::vector<int32> OpenFaces;

		/** Per-chunk region histogram for the CSR build */
		std::vector<int32> ChunkCount;

		/** Flood heaps, one per task */
		TArray<FFloodHeap> Heaps;

		/** Per-task p95 scratch */
		TArray<FFeatureRegionScratch> Scratch;

		/** Seed regions bucketed by component */
		std::vector<int32> SeedByComponent;

		/** Component -> first entry in SeedByComponent */
		std::vector<int32> ComponentSeedStart;

		/** Scatter cursor per component */
		std::vector<int32> ComponentCursor;

		/** Components holding at least one seed */
		std::vector<int32> ActiveComponents;

		/** DFS stack for leftover components */
		std::vector<int32> Stack;

		/** Next seeds scratch */
		std::vector<int32> NextSeeds;

		/** Per-region total error scratch */
		std::vector<double> Total;

		/** Per-region spread scratch */
		std::vector<double> SpreadDeg;

		/** Region order scratch */
		std::vector<int32> Order;

		/** Regions flooded by the current grow */
		std::vector<int32> ActiveRegions;

		/** Region is re-flooded in the current cap round */
		std::vector<uint8> RegionDirty;

		/** Dirty flags being widened by one ring */
		std::vector<uint8> RegionDirtyNext;
	};

	uint64 FeatureMortonCode(const Vec3& Unit);

	void ReorderFeatureMesh(FFeatureMesh& Mesh);

	void BuildFeatureAdjacency(const FFeatureMesh& Mesh, FFeatureAdjacency& Out);

	void BuildFeatureFaceGeom(const FFeatureMesh& Mesh, std::vector<FFeatureFaceGeom>& Out);
}
