// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "JouleConfig.generated.h"

USTRUCT()
struct FJOULERunConfig
{
	GENERATED_BODY()

	/** Enable visualization recording, heavy impact on performance */
	UPROPERTY(EditAnywhere, Category = "Run")
	bool bRecordViz = false;

	// TODO: Remove
	/** Voxel resolution */
	UPROPERTY(EditAnywhere, Category = "Run")
	int32 Res = 16;

	/** Number of surface cuts to allow, may stop before if none were beneficial */
	UPROPERTY(EditAnywhere, Category = "Run")
	int32 MaxCuts = 6;

	/** Iteration count for main passes */
	UPROPERTY(EditAnywhere, Category = "Run")
	int32 GeomIter = 120;

	/** Iteration count for probe passes */
	UPROPERTY(EditAnywhere, Category = "Run")
	int32 ProbeIters = 40;

	/** Threshold for which a cut is considered beneficial, energy wise */
	UPROPERTY(EditAnywhere, Category = "Run")
	double Thres = 1e-3;

	/** Weight assigned to the scaffold */
	UPROPERTY(EditAnywhere, Category = "Run")
	double WScaf = 0.01;

	/**
	 * After the UV back-transfer, check injectivity of BOTH maps: the source (decimated/cut) map and the
	 * transferred original-mesh map. Results land in FJOULEResult::bPre/bPostTransferInjective.
	 */
	UPROPERTY(EditAnywhere, Category = "Run")
	bool bValidateTransfer = false;

	/**
	 * Per-half size cap, in MiB, on the back-transfer geometry streamed to the viewer ("xfer" events). The fine
	 * half is the whole output mesh -- 24 B/vert + 16 B/tri, so ~50 MiB at 1M verts -- and it lives for the
	 * session in the capture, so an unbounded dump would bloat every recorded run. A half over the cap is
	 * SKIPPED with a log line rather than truncated; the viewer then shows that half as unavailable. 0 = no cap.
	 */
	UPROPERTY(EditAnywhere, Category = "Run")
	int32 VizTransferMaxMB = 256;
};

/** Repair (applied before partition; no-ops on clean input) */
USTRUCT()
struct FJOULERepairConfig
{
	GENERATED_BODY()

	/** Enable vertex welding on source geometry */
	UPROPERTY(EditAnywhere, Category = "Repair")
	bool bWeld = true;

	/** Weld tolerance */
	UPROPERTY(EditAnywhere, Category = "Repair")
	double WeldTolRel = 1e-6;

	/** Enable face reorientation for consistency */
	UPROPERTY(EditAnywhere, Category = "Repair")
	bool bOrient = true;

	/** Enable non-(2)manifold repair, the genus partitioning is sensitive to this */
	UPROPERTY(EditAnywhere, Category = "Repair")
	bool bNonManifold = true;
};

USTRUCT()
struct FJOULEReduceConfig
{
	GENERATED_BODY()

	/** Enables QEM-based mesh reduction, if true, a post-solve pass transfers the solution */
	UPROPERTY(EditAnywhere, Category = "Reduce")
	bool bEnabled = true;

	/** TODO: REMOVE! */
	UPROPERTY(EditAnywhere, Category = "Reduce")
	double AreaCap = 0.25;

	/** Max error on edge collapse */
	UPROPERTY(EditAnywhere, Category = "Reduce")
	double MaxError = 0.001;

	/** TODO: REMOVE! */
	UPROPERTY(EditAnywhere, Category = "Reduce")
	int32 TargetNV = -1;

	/** Enables parallel reduction, region based with global merge */
	UPROPERTY(EditAnywhere, Category = "Reduce")
	bool bParallel = true;
};

USTRUCT()
struct FJOULEPartitionConfig
{
	GENERATED_BODY()

	/** Maximum surface genus before we abandon */
	UPROPERTY(EditAnywhere, Category = "Partition")
	int32 GenusCap = 32;

	/**
	 * ArcT-cutoff for the 1-complex arrangement, prevents traversal on non-perpendicular voxel face to surface manifold.
	 * If disabled (1), we risk bad DOF-decoupling on the lattice, and potentially get suboptimal surface cuts.
	 */
	UPROPERTY(EditAnywhere, Category = "Partition")
	double ArrTangencyCutoff = 0.8;
};

USTRUCT()
struct FJOULECutConfig
{
	GENERATED_BODY()

	/** The number of potential candidates to evaluate for each probe run */
	UPROPERTY(EditAnywhere, Category = "Cuts")
	int32 SeedTopK = 16;

	/** Texel density penalty for cuts */
	UPROPERTY(EditAnywhere, Category = "Cuts")
	double PackW = 0.5;

	/** TODO: REMOVE */
	UPROPERTY(EditAnywhere, Category = "Cuts")
	int32 MaxCutsCap = -1;

	/** Correction pass that attempts to flip small inverted sliver triangles on cut selection */
	UPROPERTY(EditAnywhere, Category = "Cuts")
	int32 FlipCleanup = 30;
};

USTRUCT()
struct FJOULESeverConfig
{
	GENERATED_BODY()

	/** Allows cuts to actually sever the mesh if deemed beneficial */
	UPROPERTY(EditAnywhere, Category = "Sever")
	bool bAllow = true;

	/** Severing meshes is NOT the preferred solution, so penalize it */
	UPROPERTY(EditAnywhere, Category = "Sever")
	double Penalty = 1.0;

	/** Max depth for severs */
	UPROPERTY(EditAnywhere, Category = "Sever")
	int32 DepthCap = 2;
};

USTRUCT()
struct FJOULEHoistConfig
{
	GENERATED_BODY()

	/** Enables hoisting through radial UV clustering on high conflict areas */
	UPROPERTY(EditAnywhere, Category = "Hoist")
	bool bEnabled = true;

	/**
	 * If true, hoisted islands are not subject to a cold tutte start.
	 * This is usually fine as we aren't introducing tension anywhere, we're just alleviating it.
	 */
	UPROPERTY(EditAnywhere, Category = "Hoist")
	bool bIslandWarmStart = true;

	/** Cell wise gap before clusters are merged */
	UPROPERTY(EditAnywhere, Category = "Hoist")
	double Gap = 2.0;

	/** Proportional UV density before we consider hoisting */
	UPROPERTY(EditAnywhere, Category = "Hoist")
	double Thr = 2;

	/** Face floor before hoisting is considered */
	UPROPERTY(EditAnywhere, Category = "Hoist")
	int32 Floor = 40;

	/** Depth floor before hoisting is considered */
	UPROPERTY(EditAnywhere, Category = "Hoist")
	int32 Depth = 1;

	/** TOOD: REMOVE */
	UPROPERTY(EditAnywhere, Category = "Hoist")
	int32 Res = -1;

	/**
	 * If enabled, all cuts are rejected on hoisted regions.
	 * I still think this makes sense, but I rarely see it translate to something "good", so disabled.
	 */
	UPROPERTY(EditAnywhere, Category = "Hoist")
	bool bFreshCuts = false;

	/**
	 * Maximum number of (cell) bands to grow on hoisted regions for compliance.
	 * Hoisted regions must stay disks, technically we can do non-disk by air filling all boundary loops, but then
	 * we can no longer cold-cut cleanly.
	 */
	UPROPERTY(EditAnywhere, Category = "Hoist")
	int32 MaxBands = 6;

	/** TODO: REMOVE */
	UPROPERTY(EditAnywhere, Category = "Hoist")
	double WeldPosEps = 1e-9;

	/** TODO: REMOVE */
	UPROPERTY(EditAnywhere, Category = "Hoist")
	double WeldUvEps = 1e-4;

	/** Clip threshold for source triangle areas */
	UPROPERTY(EditAnywhere, Category = "Hoist")
	double ClipMinAreaFrac = 1e-6;

	/** Diagnostic, on failed hoists dump the data */
	UPROPERTY(EditAnywhere, Category = "Hoist")
	bool bDumpRejects = true;
};

/** JOULE<->SD blend continuation (K = target blend) and the geometric<->volumetric coupling spring */
USTRUCT()
struct FJOULEBlendConfig
{
	GENERATED_BODY()

	/** Scheduled blend target between SD / Volumetric */
	UPROPERTY(EditAnywhere, Category = "Blend")
	double SDBlend = 0.5;

	/** Quasi static blend start, 1 -> fully geometric */
	UPROPERTY(EditAnywhere, Category = "Blend")
	double KStart = 1.0;

	/** Size of each blend step */
	UPROPERTY(EditAnywhere, Category = "Blend")
	double KStep = 0.5;

	/** Patience on each quasi static blend step before committing */
	UPROPERTY(EditAnywhere, Category = "Blend")
	int32 LevelPatience = 2;

	/** TODO: REMOVE */
	UPROPERTY(EditAnywhere, Category = "Blend")
	bool bDimensionless = true;

	/** Spring coefficient between geometric and volumetric fields */
	UPROPERTY(EditAnywhere, Category = "Blend")
	double StatefulMu = 100.0;

	/** A saturating spring force (over quadratic) to be more forgiving to field irrepresentability */
	UPROPERTY(EditAnywhere, Category = "Blend")
	bool bRobustSpring = true;

	/** Coupling factor for robust spring */
	UPROPERTY(EditAnywhere, Category = "Blend")
	double RobustSigmaK = 2.0;
};

USTRUCT()
struct FJOULERoundConfig
{
	GENERATED_BODY()

	/** Maximum number of rounds to run for a given solve */
	UPROPERTY(EditAnywhere, Category = "Round")
	int32 MaxRounds = 40;

	/** Patience on each round before we committ */
	UPROPERTY(EditAnywhere, Category = "Round")
	int32 Patience = 2;

	/** Relative energy delta per round before its marked as a stall */
	UPROPERTY(EditAnywhere, Category = "Round")
	double Rel = 1e-2;

	/** Relatively energy delta per round before its marked as a plateau */
	UPROPERTY(EditAnywhere, Category = "Round")
	double PlateauRel = 5e-3;

	/** Number of plateaus before being marked as frozen */
	UPROPERTY(EditAnywhere, Category = "Round")
	int32 PlateauN = 3;

	/** Percentage wise energy tolerance before committing */
	UPROPERTY(EditAnywhere, Category = "Round")
	double EStopTol = 0.01;

	/** Window size for energy tolerance */
	UPROPERTY(EditAnywhere, Category = "Round")
	int32 EStopWin = 2;

	/** Number of iterations before we refactor (the vsymblock solver host) */
	UPROPERTY(EditAnywhere, Category = "Round")
	int32 RefactorEvery = 12;
};

USTRUCT()
struct FJOULEProbeConfig
{
	GENERATED_BODY()

	/** Patience on each probe round before we commit */
	UPROPERTY(EditAnywhere, Category = "Probe")
	int32 RoundPatience = 1;

	/** Relative energy delta per probe round before its marked as a stall */
	UPROPERTY(EditAnywhere, Category = "Probe")
	double RoundRel = 2e-2;

	/** Number of probe plateaus before being marked as frozen */
	UPROPERTY(EditAnywhere, Category = "Probe")
	int32 PlateauN = 2;

	/** Relative energy delta per probe round before its marked as a plateau */
	UPROPERTY(EditAnywhere, Category = "Probe")
	double PlateauRel = 8e-3;

	/** Lagged Hd, number of iterations before recomputing it */
	UPROPERTY(EditAnywhere, Category = "Probe")
	int32 HdEvery = 4;

	/** Lagged co-evolution, number of iterations before recomputing it */
	UPROPERTY(EditAnywhere, Category = "Probe")
	int32 CoevEvery = 4;

	/**
	 * Lagged co-evolve curvature (Q freeze + preconditioner), steps before refreezing. HARD CAP 2:
	 * the U step has no acceptance test, N>=3 diverges (needs a U-step line search first)
	 */
	UPROPERTY(EditAnywhere, Category = "Probe")
	int32 QFreezeEvery = 2;

	/**
	 * Co-evolve CG cap for probes (init/commit keep 5). A truncation: 5 iters only reach ~0.7
	 * relative residual, so lowering this changes the committed U
	 */
	UPROPERTY(EditAnywhere, Category = "Probe")
	int32 CoevolveCgIters = 2;
};

USTRUCT()
struct FJOULERefineConfig
{
	GENERATED_BODY()

	/**
	 * Enables lattice refinement on irrepresentability DURING a solve.
	 * When volumetric energies kick in during the quasi static blend, evaluate field accuracy and sub-divide where needed.
	 */
	UPROPERTY(EditAnywhere, Category = "Refine")
	bool bOnMapResidual = true;

	/** Absolute (eh) UV tolerance before subdivision is evaluated */
	UPROPERTY(EditAnywhere, Category = "Refine")
	double MapTol = 0.005;

	/** Maximum number of passes for refinement */
	UPROPERTY(EditAnywhere, Category = "Refine")
	int32 MaxRounds = 3;
};

/** Air scaffold (Ruppert/Chew refinement) */
USTRUCT()
struct FJOULEAirMeshConfig
{
	GENERATED_BODY()

	/** Minimum angle for the air-scaffold mesh triangles */
	UPROPERTY(EditAnywhere, Category = "AirMesh")
	double MinAngle = 10.0;

	/** Maximum number of points allocated for the air mesh */
	UPROPERTY(EditAnywhere, Category = "AirMesh")
	int32 MaxPts = 450;
};

USTRUCT()
struct FJOULELatticeConfig
{
	GENERATED_BODY()

	/** Number of virtual field samples for the volumetric energies */
	UPROPERTY(EditAnywhere, Category = "Grid")
	int32 FieldSamplesTotal = 4096;

	/** TODO: Reconsider */
	UPROPERTY(EditAnywhere, Category = "Grid")
	int32 SampleTotal = 0;

	/** Laplacian weight for field fits */
	UPROPERTY(EditAnywhere, Category = "Grid")
	double FieldFitLambda = 0.05;

	/** Proportional error threshold before subdividing the lattice */
	UPROPERTY(EditAnywhere, Category = "Grid")
	double Tau = 0.25;

	/** Subdivision energy floor before we stop subdividing */
	UPROPERTY(EditAnywhere, Category = "Grid")
	double ErrFloor = 0;

	/** Occasionally a leaf may only exhibit positive development if its allow to subdivide more than once, so, have a patience level */
	UPROPERTY(EditAnywhere, Category = "Grid")
	int32 Patience = 1;

	/** Maximum depth of the field octree */
	UPROPERTY(EditAnywhere, Category = "Grid")
	int32 MaxDepth = 6;

	/** TODO: REMOVE  */
	UPROPERTY(EditAnywhere, Category = "Grid")
	int32 MinTri = 0;

	/** TODO: REMOVE */
	UPROPERTY(EditAnywhere, Category = "Grid")
	int32 ForceDepth = -1;

	/** Max cone degrees before subdivision */
	UPROPERTY(EditAnywhere, Category = "Grid")
	double MaxNormalDeg = 45.0;

	/** Enforce a 2:1 balance so that neighbouring leafs can't have more than one level of subdivision between them */
	UPROPERTY(EditAnywhere, Category = "Grid")
	bool bBalance21 = true;

	/** TODO: REMOVE */
	UPROPERTY(EditAnywhere, Category = "Grid")
	bool bParallelRefine = true;

	/** TODO: REMOVE? */
	UPROPERTY(EditAnywhere, Category = "Grid")
	bool bWeldRimComplete = true;

	/** Block the connector from re-traversing a cut vertex */
	UPROPERTY(EditAnywhere, Category = "Grid")
	bool bConnectorBlockArc = true;
};

USTRUCT()
struct FJOULEProjectionConfig
{
	GENERATED_BODY()

	/** Enables projection baking */
	UPROPERTY(EditAnywhere, Category = "Projection")
	bool bBake = false;

	/** Max query radius extending beyond the mesh bounds */
	UPROPERTY(EditAnywhere, Category = "Projection")
	double Radius = 2.5;

	/** TODO: ... */
	UPROPERTY(EditAnywhere, Category = "Projection")
	int32 CellSamp = 3;

	UPROPERTY(EditAnywhere, Category = "Projection")
	double Cost = 0.001;

	/** Max SDF samples per cell */
	UPROPERTY(EditAnywhere, Category = "Projection")
	int32 SdfMax = 32;
};

USTRUCT()
struct FJOULEFieldConfig
{
	GENERATED_BODY()

	/** Grow the lattice by a fixed amount, helps keep near-surface projection well defined for a given distance */
	UPROPERTY(EditAnywhere, Category = "Field")
	bool bDilate = true;

	/** Radius to grow the lattice by */
	UPROPERTY(EditAnywhere, Category = "Field")
	double DilateDistance = 100.0;

	/** UV-wise weld tolerance before DOFs are considered the connected */
	UPROPERTY(EditAnywhere, Category = "Field")
	double DilateUVWeldTolerance = 0.01;
};

USTRUCT()
struct FJOULEConfig
{
	GENERATED_BODY()

	static JOULECORE_API FJOULEConfig Default;

	/** Set preview configuration */
	FJOULEConfig Preview() const
	{
		FJOULEConfig Config = *this;
		Config.Run.GeomIter *= 0.75f;
		Config.Run.MaxCuts = 0;
		Config.Hoist.bEnabled = false;
		return Config;
	}

	/** Run-level budget and toggles */
	UPROPERTY(EditAnywhere, Category = "Config")
	FJOULERunConfig Run;

	/** Source geometry repair */
	UPROPERTY(EditAnywhere, Category = "Config")
	FJOULERepairConfig Repair;

	/** QEM mesh reduction */
	UPROPERTY(EditAnywhere, Category = "Config")
	FJOULEReduceConfig Reduce;

	/** Genus partitioning and the cut arrangement */
	UPROPERTY(EditAnywhere, Category = "Config")
	FJOULEPartitionConfig Partition;

	/** Cut candidate selection */
	UPROPERTY(EditAnywhere, Category = "Config")
	FJOULECutConfig Cuts;

	/** Severing cuts */
	UPROPERTY(EditAnywhere, Category = "Config")
	FJOULESeverConfig Sever;

	/** Hoisting (radial UV clustering) */
	UPROPERTY(EditAnywhere, Category = "Config")
	FJOULEHoistConfig Hoist;

	/** JOULE<->SD blend continuation and coupling spring */
	UPROPERTY(EditAnywhere, Category = "Config")
	FJOULEBlendConfig Blend;

	/** Solve round budget and stop criteria */
	UPROPERTY(EditAnywhere, Category = "Config")
	FJOULERoundConfig Round;

	/** Probe-only convergence and staleness tuning */
	UPROPERTY(EditAnywhere, Category = "Config")
	FJOULEProbeConfig Probe;

	/** In-solve lattice refinement on map residual */
	UPROPERTY(EditAnywhere, Category = "Config")
	FJOULERefineConfig Refine;

	/** Air scaffold refinement */
	UPROPERTY(EditAnywhere, Category = "Config")
	FJOULEAirMeshConfig AirMesh;

	/** The adaptive field lattice */
	UPROPERTY(EditAnywhere, Category = "Config")
	FJOULELatticeConfig Lattice;

	/** Projection baking */
	UPROPERTY(EditAnywhere, Category = "Config")
	FJOULEProjectionConfig Projection;

	/** The volumetric field export */
	UPROPERTY(EditAnywhere, Category = "Config")
	FJOULEFieldConfig Field;
};

namespace JOULE
{
	struct FBuildContext
	{
		explicit FBuildContext(const FJOULEConfig& InConfig) : Config(InConfig)
		{
			/** */
		}

		const FJOULEConfig& Config;
	};

	JOULECORE_API const FJOULEConfig& GetSettings();
}
