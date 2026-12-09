// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Reduce/FeatureReduce.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Reduce/FeaturePartition.h"
#include "JOULECore/Internal/JOULE/Reduce/Reduce.h"
#include "JOULECore/Internal/JOULE/Reduce/RegionDecimate.h"
#include "JOULECore/Internal/JOULE/Reduce/WorkMesh.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"
#include "HAL/PlatformTime.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

static constexpr int32  GFeatureReduceMinRegions       = 8;
static constexpr double GFeatureReduceProxyEpsScale    = 2.0;
static constexpr double GFeatureReduceProxyRatio       = 10.0;
static constexpr int32  GFeatureReduceProxyLloyd       = 0;
static constexpr int32  GFeatureReduceProxyGrows       = 0;
static constexpr int32  GFeatureReduceFineLloyd        = 5;
static constexpr uint64 GFeatureReduceRandomSeed       = 8;
static constexpr int32  GFeatureReduceSeedSearchRadius = 64;
static constexpr int32  GFeatureReduceFaceBatch        = 8192;
static constexpr double GFeatureReduceTinyExtent       = 1e-12;

static JOULE::Vec3 FeatureReduceFaceCentroid(const JOULE::FFeatureMesh& Mesh, int32 Face)
{
	return (Mesh.Pos[Mesh.Tri[3 * Face]] + Mesh.Pos[Mesh.Tri[3 * Face + 1]] + Mesh.Pos[Mesh.Tri[3 * Face + 2]]) / 3.0;
}

static uint64 FeatureReduceFaceMorton(const JOULE::FFeatureMesh& Mesh, int32 Face, const JOULE::Vec3& Lo, const JOULE::Vec3& Extent)
{
	return JOULE::FeatureMortonCode((FeatureReduceFaceCentroid(Mesh, Face) - Lo).cwiseQuotient(Extent) * JOULE::GFeatureMortonMax);
}

static void FeatureReduceMapSeeds(const JOULE::FFeatureMesh& Fine, const JOULE::FFeatureMesh& Proxy, const std::vector<int32>& ProxySeeds, std::vector<int32>& OutSeeds)
{
	const int32 NumFaces = Fine.NumFaces();

	JOULE::Vec3 Lo = JOULE::Vec3::Constant(std::numeric_limits<double>::max());
	JOULE::Vec3 Hi = JOULE::Vec3::Constant(-std::numeric_limits<double>::max());
	for (const JOULE::Vec3& P : Fine.Pos)
	{
		Lo = Lo.cwiseMin(P);
		Hi = Hi.cwiseMax(P);
	}

	// The fine mesh is in Morton order, so its codes are sorted
	const JOULE::Vec3 Extent = (Hi - Lo).cwiseMax(JOULE::Vec3::Constant(GFeatureReduceTinyExtent));
	std::vector<uint64> Codes(NumFaces);
	ParallelFor(TEXT("FeatureFineMorton"), NumFaces, GFeatureReduceFaceBatch, [&](int32 Face)
	{
		Codes[Face] = FeatureReduceFaceMorton(Fine, Face, Lo, Extent);
	});

	// Every proxy seed lands on the nearest untaken fine face of its Morton window
	std::vector<uint8> Taken(NumFaces, 0);
	OutSeeds.clear();
	OutSeeds.reserve(ProxySeeds.size());
	for (int32 ProxySeed : ProxySeeds)
	{
		const JOULE::Vec3 Target = FeatureReduceFaceCentroid(Proxy, ProxySeed);
		const uint64 Code = FeatureReduceFaceMorton(Proxy, ProxySeed, Lo, Extent);
		const int32 At = std::clamp(static_cast<int32>(std::lower_bound(Codes.begin(), Codes.end(), Code) - Codes.begin()), 0, NumFaces - 1);
		int32 Best = -1;
		double BestDist = std::numeric_limits<double>::max();
		for (int32 Face = std::max(0, At - GFeatureReduceSeedSearchRadius); Face < std::min(NumFaces, At + GFeatureReduceSeedSearchRadius + 1); Face++)
		{
			const double Dist = (FeatureReduceFaceCentroid(Fine, Face) - Target).squaredNorm();
			if (!Taken[Face] && Dist < BestDist)
			{
				Best = Face;
				BestDist = Dist;
			}
		}

		if (Best >= 0)
		{
			Taken[Best] = 1;
			OutSeeds.push_back(Best);
		}
	}
}

void JOULE::FeatureReduce(FWorkMesh& Work, const FReduceOptions& Options, FFeatureReduceStats& OutStats)
{
	const double T0 = FPlatformTime::Seconds();

	// The live repaired surface, faces in Morton order and vertices in order of first use
	FFeatureMesh Fine;
	Fine.Pos = Work.Pos;
	Fine.Tri.reserve(Work.Tri.size());
	for (int32 Face = 0; Face < Work.NumFaceSlots(); Face++)
	{
		if (!Work.Alive(Face))
		{
			continue;
		}

		for (int32 k = 0; k < 3; k++)
		{
			Fine.Tri.push_back(Work.Corner(Face, k));
		}
	}

	ReorderFeatureMesh(Fine);
	FFeatureAdjacency Adj;
	BuildFeatureAdjacency(Fine, Adj);
	std::vector<FFeatureFaceGeom> Geom;
	BuildFeatureFaceGeom(Fine, Geom);

	const int32 NumFaces = Fine.NumFaces();

	FFeaturePartitionParams Params;
	Params.NumRegions = std::max(GFeatureReduceMinRegions, static_cast<int32>(std::lround(NumFaces / Options.FeatureFacesPerRegion)));
	Params.MaxSpreadDeg = Options.FeatureSpreadDeg;
	Params.RandomSeed = GFeatureReduceRandomSeed;
	Params.bVerbose = Options.bVerbose;

	// Proxy: a budgeted unconstrained decimation to a looser envelope carries the whole seeding schedule
	FRegionDecimateParams ProxyDecimate;
	ProxyDecimate.Eps = Options.MaxError * GFeatureReduceProxyEpsScale;
	ProxyDecimate.TargetFaceRatio = GFeatureReduceProxyRatio;
	ProxyDecimate.bVerbose = false;
	std::vector<int32> OneRegion(NumFaces, 0);
	FFeatureMesh Proxy;
	FRegionDecimateTiming ProxyDecimateTiming;
	RegionDecimate(Fine, Adj, OneRegion, 1, ProxyDecimate, Proxy, ProxyDecimateTiming);

	ReorderFeatureMesh(Proxy);
	FFeatureAdjacency ProxyAdj;
	BuildFeatureAdjacency(Proxy, ProxyAdj);
	std::vector<FFeatureFaceGeom> ProxyGeom;
	BuildFeatureFaceGeom(Proxy, ProxyGeom);
	const double T1 = FPlatformTime::Seconds();

	FFeaturePartitionParams ProxyParams = Params;
	ProxyParams.GrowsPerRefine = GFeatureReduceProxyGrows;
	ProxyParams.NumIters = GFeatureReduceProxyLloyd;
	ProxyParams.bVerbose = false;
	FFeaturePartition ProxyPartition;
	ProxyPartition.Mesh = &Proxy;
	ProxyPartition.Adj = &ProxyAdj;
	ProxyPartition.Geom = &ProxyGeom;
	FFeaturePartitionTiming ProxyTiming;
	ProxyPartition.Run(ProxyParams, ProxyTiming);

	std::vector<int32> ProxySeeds;
	ProxyPartition.SeedsFromLabels(ProxyPartition.NumRegions, ProxySeeds);
	std::vector<int32> FineSeeds;
	FeatureReduceMapSeeds(Fine, Proxy, ProxySeeds, FineSeeds);
	const double T2 = FPlatformTime::Seconds();

	if (Options.bVerbose)
	{
		JOULE_LOG(Display, Reduce, "Feature proxy: %d of %d faces (ratio %g, eps x%g) in %.2fs; %d regions in %.2fs (%d floods), %zu seeds mapped (%.2fs)",
			Proxy.NumFaces(), NumFaces, GFeatureReduceProxyRatio, GFeatureReduceProxyEpsScale, T1 - T0,
			ProxyPartition.NumRegions, T2 - T1, ProxyTiming.NumFloods, FineSeeds.size(), T2 - T0);
	}

	// A few full-resolution Lloyd steps from the mapped seeds, then the cap
	FFeaturePartitionParams FineParams = Params;
	FineParams.NumIters = GFeatureReduceFineLloyd;
	FFeaturePartition Partition;
	Partition.Mesh = &Fine;
	Partition.Adj = &Adj;
	Partition.Geom = &Geom;
	FFeaturePartitionTiming Timing;
	Partition.RunRefine(FineParams, FineSeeds, Timing);

	FRegionDecimateParams DecimateParams;
	DecimateParams.Eps = Options.MaxError;
	DecimateParams.bLiveGroups = true;
	DecimateParams.NumGridPasses = 4;
	DecimateParams.bVerbose = Options.bVerbose;
	FFeatureMesh Coarse;
	FRegionDecimateTiming DecimateTiming;
	RegionDecimate(Fine, Adj, Partition.Label, Partition.NumRegions, DecimateParams, Coarse, DecimateTiming);
	OutStats.Collapses = DecimateTiming.NumCollapses;

	// The coarse surface replaces the work mesh; the caller rebuilds incidence
	Work.Pos = Coarse.Pos;
	Work.Tri = Coarse.Tri;
	Work.FDead.assign(Coarse.NumFaces(), 0);
	Work.Quadrics.clear();
	Work.InvalidateEdgePartners();

	if (Options.bVerbose)
	{
		JOULE_LOG(Display, Reduce, "Feature reduce: %d regions, %d anchors, %lld collapses -> %d verts / %d faces; partition %.2fs (seeding %.2fs, lloyd %.2fs / %d iters, cap %.2fs / %d rounds, %d floods), decimate %.2fs (%.2fs)",
			Partition.NumRegions, DecimateTiming.NumAnchors, static_cast<long long>(DecimateTiming.NumCollapses),
			Coarse.NumVerts(), Coarse.NumFaces(), T2 - T0 + Timing.SeedSeconds + Timing.LloydSeconds + Timing.CapSeconds,
			T2 - T0 + Timing.SeedSeconds, Timing.LloydSeconds, Timing.NumLloydIters, Timing.CapSeconds, Timing.NumCapRounds,
			Timing.NumFloods, DecimateTiming.SetupSeconds + DecimateTiming.ParallelSeconds + DecimateTiming.SerialSeconds,
			FPlatformTime::Seconds() - T0);
	}
}
