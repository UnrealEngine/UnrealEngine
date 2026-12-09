// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "JouleConfig.generated.h"

UENUM()
enum class EJOULETransferMode : uint8
{
	/** Conformal projection, requires ReduceMode::Feature to avoid folds */
	Projection,
	
	/** Just uses the volumetric lattice for immediate transfers, fast, but inaccurate */
	VolumetricApproximate
};

UENUM()
enum class EJOULEReduceMode : uint8
{
	/** Preserves features to projection conformance, accurate but slow */
	Feature,
	
	/** Approximate cluster reduction, fast but destructive */
	ClusterApproximate
};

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

	/** Displace hosted fine vertices onto the solved field's uv */
	UPROPERTY(EditAnywhere, Category = "Run")
	bool bFieldConsistentTransfer = true;

	/** How the solved coarse map reaches the fine mesh */
	UPROPERTY(EditAnywhere, Category = "Run")
	EJOULETransferMode TransferMode = EJOULETransferMode::Projection;

	/**
	 * Per-half size cap, in MiB, on the back-transfer geometry streamed to the viewer ("xfer" events). The fine
	 * half is the whole output mesh -- 24 B/vert + 16 B/tri, so ~50 MiB at 1M verts -- and it lives for the
	 * session in the capture, so an unbounded dump would bloat every recorded run. A half over the cap is
	 * SKIPPED with a log line rather than truncated; the viewer then shows that half as unavailable. 0 = no cap.
	 */
	UPROPERTY(EditAnywhere, Category = "Run")
	int32 VizTransferMaxMB = 256;

	/** Charts solved at once in a partitioned solve */
	UPROPERTY(EditAnywhere, Category = "Run")
	int32 MaxConcurrentCharts = 4;
};

USTRUCT()
struct FJOULEReduceConfig
{
	GENERATED_BODY()

	/** Enables QEM-based mesh reduction, if true, a post-solve pass transfers the solution */
	UPROPERTY(EditAnywhere, Category = "Reduce")
	bool bEnabled = true;

	/** Max error on edge collapse */
	UPROPERTY(EditAnywhere, Category = "Reduce")
	double MaxError = 0.001;

	/** TODO: REMOVE! */
	UPROPERTY(EditAnywhere, Category = "Reduce")
	int32 TargetNV = -1;

	/** Enables parallel reduction, region based with global merge */
	UPROPERTY(EditAnywhere, Category = "Reduce")
	bool bParallel = true;

	/** Max p95 normal deviation per region in degrees */
	UPROPERTY(EditAnywhere, Category = "Reduce")
	double FeatureSpreadDeg = 30.0;

	/** Fine faces per target region before the spread cap */
	UPROPERTY(EditAnywhere, Category = "Reduce")
	double FeatureFacesPerRegion = 169.7275;

	/** Which reducer builds the coarse mesh */
	UPROPERTY(EditAnywhere, Category = "Reduce")
	EJOULEReduceMode Mode = EJOULEReduceMode::Feature;

	/** Grid cells along the longest bbox axis of the cluster reduce */
	UPROPERTY(EditAnywhere, Category = "Reduce")
	int32 ClusterCells = 64;

	/** Coarse components with fewer faces are dropped by the cluster reduce */
	UPROPERTY(EditAnywhere, Category = "Reduce")
	int32 ClusterMinComponentFaces = 20;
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

	/** Longest handle loop cut in mesh space, in finest lattice cells */
	UPROPERTY(EditAnywhere, Category = "Partition")
	double MeshHandleMaxCells = 2.0;

	/** Seam interior boundary loops out to the outer one */
	UPROPERTY(EditAnywhere, Category = "Partition")
	bool bSeamHolesToBoundary = false;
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
	bool bEnabled = false;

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
};

USTRUCT()
struct FJOULESpringConfig
{
	GENERATED_BODY()

	/** Spring coefficient between geometric and volumetric fields */
	UPROPERTY(EditAnywhere, Category = "Spring")
	double StatefulMu = 1000.0;

	/** A saturating spring force (over quadratic) to be more forgiving to field irrepresentability */
	UPROPERTY(EditAnywhere, Category = "Spring")
	bool bRobustSpring = true;

	/** Coupling factor for robust spring */
	UPROPERTY(EditAnywhere, Category = "Spring")
	double RobustSigmaK = 2.0;
};

USTRUCT()
struct FJOULEBlendConfig
{
	GENERATED_BODY()

	FJOULEBlendConfig()
	{
		// Surface projection requires near-exact trilinear reconstruction,
		// therefore we disable the robust spring on late, and let it converge as best it can.
		// The downside is that this can explode.
		LateSpring.StatefulMu    = 10000;
		LateSpring.bRobustSpring = false;
	}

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

	/** Spring while the map and the field still explore their own basins */
	UPROPERTY(EditAnywhere, Category = "Blend")
	FJOULESpringConfig EarlySpring;

	/** Spring for the final rounds, once the early phase has stopped */
	UPROPERTY(EditAnywhere, Category = "Blend")
	FJOULESpringConfig LateSpring;

	/** In the late rounds the volumetric terms target the map's own tangential frame instead of a conformal one, with no change along the normal */
	UPROPERTY(EditAnywhere, Category = "Blend")
	bool bLateExtension = true;

	/** Extension target interpolated from area-weighted per-vertex gradients instead of the host triangle's constant */
	UPROPERTY(EditAnywhere, Category = "Blend")
	bool bLateExtensionSmooth = false;

	/** Volumetric terms target the map's frame from the first round, not only in the late rounds */
	UPROPERTY(EditAnywhere, Category = "Blend")
	bool bExtensionFromStart = false;

	/** Run every late round, ignoring convergence, stall and plateau stops */
	UPROPERTY(EditAnywhere, Category = "Blend")
	bool bLateFullRounds = false;

	/** Rounds to run with the late spring after the early phase stops, 0 disables the late phase */
	UPROPERTY(EditAnywhere, Category = "Blend")
	int32 LateSpringRounds = 3;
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

	/** Lagged co-evolution, number of iterations before recomputing it */
	UPROPERTY(EditAnywhere, Category = "Round")
	int32 CoevEvery = 4;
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

	/** Trilinear fit rms over cell size times map gradient above which a leaf is under-resolved */
	UPROPERTY(EditAnywhere, Category = "Refine")
	double MapBetaTol = 0.03;

	/** Chart-normalized per-triangle SD growth since the field went live above which a leaf counts as harmed */
	UPROPERTY(EditAnywhere, Category = "Refine")
	double SDHarmTol = 1.0;

	/** Over-tolerance test for map-residual refinement is the SD harm signal instead of beta */
	UPROPERTY(EditAnywhere, Category = "Refine")
	bool bMapGateSDHarm = true;

	/** Maximum number of passes for refinement */
	UPROPERTY(EditAnywhere, Category = "Refine")
	int32 MaxRounds = 8;

	/** Leaves at or past this depth are never marked for map-residual refinement, regardless of tolerance */
	UPROPERTY(EditAnywhere, Category = "Refine")
	int32 MapMaxDepth = 10;
};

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
	double ErrFloor = 1e-6f;

	/** Occasionally a leaf may only exhibit positive development if its allow to subdivide more than once, so, have a patience level */
	UPROPERTY(EditAnywhere, Category = "Grid")
	int32 Patience = 1;

	/** Maximum depth of the field octree */
	UPROPERTY(EditAnywhere, Category = "Grid")
	int32 MaxDepth = 8;

	/** TODO: REMOVE  */
	UPROPERTY(EditAnywhere, Category = "Grid")
	int32 MinTri = 0;

	/** TODO: REMOVE */
	UPROPERTY(EditAnywhere, Category = "Grid")
	int32 ForceDepth = -1;

	/** Max cone degrees before subdivision */
	UPROPERTY(EditAnywhere, Category = "Grid")
	double MaxNormalDeg = 120.0;

	/** Enforce a 2:1 balance so that neighbouring leafs can't have more than one level of subdivision between them */
	UPROPERTY(EditAnywhere, Category = "Grid")
	bool bBalance21 = true;

	/** TODO: REMOVE */
	UPROPERTY(EditAnywhere, Category = "Grid")
	bool bParallelRefine = true;

	/** TODO: REMOVE? */
	UPROPERTY(EditAnywhere, Category = "Grid")
	bool bWeldRimComplete = true;

	/** Weld corner slots only between cells whose surface is one connected piece within the corner's 2x2x2 block */
	UPROPERTY(EditAnywhere, Category = "Grid")
	bool bWeldConnectivity = true;

	/** Block the connector from re-traversing a cut vertex */
	UPROPERTY(EditAnywhere, Category = "Grid")
	bool bConnectorBlockArc = true;

	/** Minimum quadrature samples per surface leaf, topped up and per-leaf renormalized; 0 keeps the plain area draw */
	UPROPERTY(EditAnywhere, Category = "Grid")
	int32 FieldSamplesLeafFloor = 8;

	/** Weight of a volume sample against a surface sample of its leaf; 0 places none */
	UPROPERTY(EditAnywhere, Category = "Grid")
	double FieldVolumeWeight = 0.5;

	/** A leaf corner whose largest trilinear weight over the leaf's surface samples falls below this gets a volume sample */
	UPROPERTY(EditAnywhere, Category = "Grid")
	double FieldVolumeCornerWeight = 0.05;

	/** Where along the leaf a corner's volume sample sits, as a fraction of the side in from that corner */
	UPROPERTY(EditAnywhere, Category = "Grid")
	double FieldVolumeInset = 0.25;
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
	double DilateDistance = 256.0;

	/** UV-wise weld tolerance before DOFs are considered the connected */
	UPROPERTY(EditAnywhere, Category = "Field")
	double DilateUVWeldTolerance = 0.01;

	/** Fill the source corners the solver left undetermined from the surface even when nothing is grown; off exports the solver's field as it stands */
	UPROPERTY(EditAnywhere, Category = "Field")
	bool bDilateFillUndetermined = false;

	/** Before the dilation, pull every source leaf's off-surface samples onto the surface's uv, giving the leaves that cannot be held there corners of their own */
	UPROPERTY(EditAnywhere, Category = "Field")
	bool bPostProcess = true;

	/** Atlas distance inside the surface's uv a pulled sample is placed */
	UPROPERTY(EditAnywhere, Category = "Field")
	double PostProcessInset = 0.001;

	/** Atlas distance off the surface's uv a sample may sit and still count as on it */
	UPROPERTY(EditAnywhere, Category = "Field")
	double PostProcessTolerance = 0.0001;

	/** Samples per axis across every source leaf, corners included */
	UPROPERTY(EditAnywhere, Category = "Field")
	int32 PostProcessSamples = 8;

	/** Weight of a pull row against a vertex uv row */
	UPROPERTY(EditAnywhere, Category = "Field")
	double PostProcessWeight = 10.0;
};

USTRUCT()
struct FJOULEConfig
{
	GENERATED_BODY()

	/** Set preview configuration */
	FJOULEConfig Preview() const
	{
		FJOULEConfig Config = *this;
		Config.Run.GeomIter = 45;
		Config.Run.MaxCuts = 0;
		Config.Hoist.bEnabled = false;
		Config.Reduce.Mode = EJOULEReduceMode::ClusterApproximate;
		Config.Run.TransferMode = EJOULETransferMode::VolumetricApproximate;
		Config.Run.bFieldConsistentTransfer = false;
		Config.Lattice.MaxDepth = 5;
		Config.Lattice.FieldSamplesTotal = 2048;
		Config.Round.MaxRounds = 2;
		Config.Blend.KStart = 0.5;
		Config.Blend.LateSpringRounds = 1;
		Config.AirMesh.MaxPts = 100;
		Config.Field.bDilate = false;
		Config.Field.bPostProcess = false;
		return Config;
	}

	/** The editor's live configuration, seeded by hosts; the pipeline reads only its FBuildContext */
	static JOULECORE_API FJOULEConfig Default;

	/** Run-level budget and toggles */
	UPROPERTY(EditAnywhere, Category = "Config")
	FJOULERunConfig Run;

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
	struct FJOULECancel;

	struct FBuildContext
	{
		explicit FBuildContext(const FJOULEConfig& InConfig, const FJOULECancel* InCancel = nullptr)
			: Config(InConfig)
			, Cancel(InCancel)
		{
		}

		/** The run's settings; the only configuration channel */
		const FJOULEConfig& Config;

		/** The run's cancellation token, polled at stage and round boundaries; null never cancels */
		const FJOULECancel* Cancel = nullptr;
	};

	JOULECORE_API FString ConfigToText(const FJOULEConfig& Config);

	JOULECORE_API bool ConfigFromText(const FString& Text, FJOULEConfig& OutConfig);
}
