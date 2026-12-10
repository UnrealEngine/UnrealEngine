// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialCache/MaterialCacheGlobalFieldGrid.h"
#include "MaterialCache/MaterialCacheField.h"
#include "MaterialCache/MaterialCacheFieldProvider.h"
#include "MaterialCache/MaterialCacheGlobalFieldGridShaders.h"
#include "MaterialCache/MaterialCacheStats.h"
#include "MaterialCacheDefinitions.h"
#include "GlobalRenderResources.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Math/DoubleFloat.h"
#include "LogRenderer.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "RHI.h"
#include "ShaderPrintParameters.h"
#include "Stats/Stats.h"

DECLARE_MEMORY_STAT(TEXT("Grid cells"), STAT_MaterialCacheCpu_GridCells, STATGROUP_MaterialCacheCPU);
DECLARE_MEMORY_STAT(TEXT("Grid fields"), STAT_MaterialCacheCpu_GridFields, STATGROUP_MaterialCacheCPU);
DECLARE_MEMORY_STAT(TEXT("Grid upload staging"), STAT_MaterialCacheCpu_GridUploads, STATGROUP_MaterialCacheCPU);

DECLARE_MEMORY_STAT_POOL(TEXT("Grid cells"), STAT_MaterialCacheGpu_GridCells, STATGROUP_MaterialCacheGPUGrid, FPlatformMemory::MCR_GPU);
DECLARE_MEMORY_STAT_POOL(TEXT("Grid nodes"), STAT_MaterialCacheGpu_GridNodes, STATGROUP_MaterialCacheGPUGrid, FPlatformMemory::MCR_GPU);
DECLARE_MEMORY_STAT_POOL(TEXT("Grid contests"), STAT_MaterialCacheGpu_GridContests, STATGROUP_MaterialCacheGPUGrid, FPlatformMemory::MCR_GPU);
DECLARE_MEMORY_STAT_POOL(TEXT("Grid leaves"), STAT_MaterialCacheGpu_GridLeaves, STATGROUP_MaterialCacheGPUGrid, FPlatformMemory::MCR_GPU);

DECLARE_DWORD_COUNTER_STAT(TEXT("Global grid instances"), STAT_MaterialCacheGlobalGridFields, STATGROUP_MaterialCacheCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Global grid placements"), STAT_MaterialCacheGlobalGridPlacements, STATGROUP_MaterialCacheCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Global grid cells reached"), STAT_MaterialCacheGlobalGridBlockCount, STATGROUP_MaterialCacheCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Global grid cells built"), STAT_MaterialCacheGlobalGridBuiltCells, STATGROUP_MaterialCacheCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Global grid cells covered"), STAT_MaterialCacheGlobalGridCovered, STATGROUP_MaterialCacheCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Global grid records"), STAT_MaterialCacheGlobalGridRecords, STATGROUP_MaterialCacheCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Global grid nodes"), STAT_MaterialCacheGlobalGridNodes, STATGROUP_MaterialCacheCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Global grid contests"), STAT_MaterialCacheGlobalGridContests, STATGROUP_MaterialCacheCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Global grid leaves"), STAT_MaterialCacheGlobalGridLeaves, STATGROUP_MaterialCacheCPU);
DECLARE_DWORD_COUNTER_STAT(TEXT("Global grid rebuilds"), STAT_MaterialCacheGlobalGridRebuilds, STATGROUP_MaterialCacheCPU);

DECLARE_CYCLE_STAT(TEXT("Grid update"), STAT_MaterialCache_GridUpdate, STATGROUP_MaterialCacheCPU);

DECLARE_GPU_STAT_NAMED(MaterialCacheGlobalGridWalk,    TEXT("MaterialCache GlobalGrid Walk"));
DECLARE_GPU_STAT_NAMED(MaterialCacheGlobalGridRecords, TEXT("MaterialCache GlobalGrid Records"));

static TAutoConsoleVariable<float> CVarMaterialCacheGlobalGridCellSize(
	TEXT("r.MaterialCache.GlobalGrid.CellSize"),
	12800.0f,
	TEXT("World size of one global field grid cell, in world units. Default is 128m"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarMaterialCacheGlobalGridResolution(
	TEXT("r.MaterialCache.GlobalGrid.Resolution"),
	32,
	TEXT("Cells per axis in the global field grid"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<float> CVarMaterialCacheGlobalGridVoxelSize(
	TEXT("r.MaterialCache.GlobalGrid.VoxelSize"),
	50.0f,
	TEXT("World size of one voxel on the global field grid's lattice, in world units"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarMaterialCacheGlobalGridContest(
	TEXT("r.MaterialCache.GlobalGrid.Contest"),
	1,
	TEXT("How a slot two fields reach is resolved\n")
	TEXT(" 0: larger coverage keeps it\n")
	TEXT(" 1: split by a plane (default)"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarMaterialCacheGlobalGridFisherContest(
	TEXT("r.MaterialCache.GlobalGrid.FisherContest"),
	1,
	TEXT("Plane splitting a contested slot\n")
	TEXT(" 0: bisector of the surface planes\n")
	TEXT(" 1: Fisher discriminant of the surface moments (default)"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarMaterialCacheGlobalGridBoundaryTest(
	TEXT("r.MaterialCache.GlobalGrid.BoundaryTest"),
	0,
	TEXT("Which fields count as present in a slot\n")
	TEXT(" 0: any field reaching it (default)\n")
	TEXT(" 1: fields whose open edge the slot is not past"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarMaterialCacheGlobalGridShareContests(
	TEXT("r.MaterialCache.GlobalGrid.ShareContests"),
	1,
	TEXT("Contest records per node\n")
	TEXT(" 0: one per contested slot\n")
	TEXT(" 1: one per pair of field cells (default)"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarMaterialCacheGlobalGridWideEntries(
	TEXT("r.MaterialCache.GlobalGrid.WideEntries"),
	1,
	TEXT("1: root cells one translated sparse field owns map straight to its slots, skipping the field header"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarMaterialCacheGlobalGridStartNodes(
	TEXT("r.MaterialCache.GlobalGrid.StartNodes"),
	1,
	TEXT("1: direct leaves of fields whose cells are 2, 4 or 8 slots wide start the walk at the deepest node holding the slot"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarMaterialCacheGlobalGridReport(
	TEXT("r.MaterialCache.GlobalGrid.Report"),
	0,
	TEXT("1: log every registered instance on each build"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarMaterialCacheGlobalGridRebuildEveryFrame(
	TEXT("r.MaterialCache.GlobalGrid.RebuildEveryFrame"),
	0,
	TEXT("1: rebuild the global field grid on the GPU every frame, whether or not anything changed."),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarMaterialCacheGlobalGridAsyncCompute(
	TEXT("r.MaterialCache.GlobalGrid.AsyncCompute"),
	0,
	TEXT("1: run the global field grid build on async compute"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarMaterialCacheGlobalGridStats(
	TEXT("r.MaterialCache.GlobalGrid.Stats"),
	0,
	TEXT("1: print the global field grid build's counters on screen"),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<int32> CVarMaterialCacheGlobalGridMaxNodes(
	TEXT("r.MaterialCache.GlobalGrid.MaxNodes"),
	0,
	TEXT("Most nodes the global field grid may allocate, 256 bytes each. 0 grows to demand"),
	ECVF_RenderThreadSafe
);

static constexpr double GMaterialCacheGlobalGridWideCubicTolerance = 1e-6;
static constexpr float GMaterialCacheGlobalGridWideRotationTolerance = 1e-4f;
static constexpr double GMaterialCacheGlobalGridWideScaleTolerance = 1e-4;

static uint32 MaterialCacheGlobalGridShareWave()
{
	if (CVarMaterialCacheGlobalGridShareContests.GetValueOnRenderThread() == 0 || 
		!GRHISupportsWaveOperations || GRHIMinimumWaveSize != GRHIMaximumWaveSize)
	{
		return 0;
	}

	return (GRHIMinimumWaveSize == 32 || GRHIMinimumWaveSize == 64) ? GRHIMinimumWaveSize : 0;
}

namespace
{	
	int32 FlatIndex(const FIntVector& Coord, const FIntVector& Size)
	{
		return (Coord.Z * Size.Y + Coord.Y) * Size.X + Coord.X;
	}

	FVector FieldCellOfWorld(const FMaterialCacheFieldData& Field, const FVector& Origin, const FVector& Relative)
	{
		const FVector Local = Field.LocalToWorld.InverseTransformPosition(Relative + Origin);

		return (Local - FVector(Field.Desc.Offset)) * FVector(Field.Desc.InvExtent) * FVector(Field.Desc.CellGrid);
	}

	FVector WorldOfFieldCell(const FMaterialCacheFieldData& Field, const FVector& Origin, const FVector& Cell)
	{
		const FVector Local = Cell / (FVector(Field.Desc.InvExtent) * FVector(Field.Desc.CellGrid)) + FVector(Field.Desc.Offset);

		return Field.LocalToWorld.TransformPosition(Local) - Origin;
	}

	uint32 PackCellGrid(const FIntVector& Grid)
	{
		check(Grid.GetMax() <= static_cast<int32>(MATERIAL_CACHE_GLOBAL_GRID_CELL_GRID_MASK));

		return static_cast<uint32>(Grid.X)
			| (static_cast<uint32>(Grid.Y) << MATERIAL_CACHE_GLOBAL_GRID_CELL_GRID_BITS)
			| (static_cast<uint32>(Grid.Z) << (2 * MATERIAL_CACHE_GLOBAL_GRID_CELL_GRID_BITS));
	}

	void WriteAffineRows(const FVector& AtZero, const FVector& AtX, const FVector& AtY, const FVector& AtZ, FVector4f* OutRows)
	{
		for (int32 i = 0; i < 3; i++)
		{
			OutRows[i] = FVector4f(
				static_cast<float>(AtX[i] - AtZero[i]),
				static_cast<float>(AtY[i] - AtZero[i]),
				static_cast<float>(AtZ[i] - AtZero[i]),
				static_cast<float>(AtZero[i]));
		}
	}

	double OverlapVolume(const FBox& A, const FBox& B)
	{
		const FBox Overlap = A.Overlap(B);

		return Overlap.IsValid ? Overlap.GetVolume() : 0.0;
	}

	FIntVector QuantizeVector(const FVector& Value, double Quantum)
	{
		return FIntVector(
			FMath::RoundToInt32(Value.X / Quantum),
			FMath::RoundToInt32(Value.Y / Quantum),
			FMath::RoundToInt32(Value.Z / Quantum));
	}

	bool OrderCells(const FIntVector& A, const FIntVector& B)
	{
		if (A.Z != B.Z)
		{
			return A.Z < B.Z;
		}

		if (A.Y != B.Y)
		{
			return A.Y < B.Y;
		}

		return A.X < B.X;
	}

	uint32 GroupsOf(uint32 Elements, uint32 PerGroup)
	{
		return FMath::DivideAndRoundUp(Elements, PerGroup);
	}

	FIntVector WrappedGroups(uint32 Groups)
	{
		return FIntVector(
			static_cast<int32>(FMath::Min(Groups, MATERIAL_CACHE_GLOBAL_GRID_MAX_GROUPS)),
			static_cast<int32>(FMath::DivideAndRoundUp(FMath::Max(Groups, 1u), MATERIAL_CACHE_GLOBAL_GRID_MAX_GROUPS)),
			1);
	}

	FMaterialCacheGlobalFieldGridBuildParameters* AllocBuildParameters(FRDGBuilder& GraphBuilder, const FMaterialCacheGlobalFieldGridBuildParameters& Common, FRDGBufferRef IndirectArgsBuffer)
	{
		FMaterialCacheGlobalFieldGridBuildParameters* Parameters = GraphBuilder.AllocParameters<FMaterialCacheGlobalFieldGridBuildParameters>();
		*Parameters = Common;
		Parameters->IndirectArgs       = nullptr;
		Parameters->IndirectArgsBuffer = IndirectArgsBuffer;

		return Parameters;
	}
}

FMaterialCacheGlobalFieldGrid::FMaterialCacheGlobalFieldGrid()
	: FieldsHostStat(GET_STATFNAME(STAT_MaterialCacheCpu_GridFields), EMaterialCacheMemoryKind::Cpu)
	, CellsHostStat(GET_STATFNAME(STAT_MaterialCacheCpu_GridCells), EMaterialCacheMemoryKind::Cpu)
	, UploadHostStat(GET_STATFNAME(STAT_MaterialCacheCpu_GridUploads), EMaterialCacheMemoryKind::Cpu)
	, GridBufferStat(GET_STATFNAME(STAT_MaterialCacheGpu_GridCells), EMaterialCacheMemoryKind::GpuGrid)
	, NodesBufferStat(GET_STATFNAME(STAT_MaterialCacheGpu_GridNodes), EMaterialCacheMemoryKind::GpuGrid)
	, ContestsBufferStat(GET_STATFNAME(STAT_MaterialCacheGpu_GridContests), EMaterialCacheMemoryKind::GpuGrid)
	, LeavesBufferStat(GET_STATFNAME(STAT_MaterialCacheGpu_GridLeaves), EMaterialCacheMemoryKind::GpuGrid)
{
	WalkCapacity    = MATERIAL_CACHE_GLOBAL_GRID_MIN_WALK;
	NodeCapacity    = MATERIAL_CACHE_GLOBAL_GRID_MIN_NODES;
	ContestCapacity = MATERIAL_CACHE_GLOBAL_GRID_MIN_CONTESTS;
	LeafCapacity    = MATERIAL_CACHE_GLOBAL_GRID_MIN_LEAVES;

	ApplySettings();
}

FMaterialCacheGlobalFieldGrid::~FMaterialCacheGlobalFieldGrid() = default;

bool FMaterialCacheGlobalFieldGrid::ApplySettings()
{
	const double NewCellSize = FMath::Max(1.0, static_cast<double>(CVarMaterialCacheGlobalGridCellSize.GetValueOnAnyThread()));
	const uint32 NewResolution = static_cast<uint32>(FMath::Clamp(CVarMaterialCacheGlobalGridResolution.GetValueOnAnyThread(), 1, MATERIAL_CACHE_GLOBAL_GRID_MAX_RESOLUTION));

	const double RequestedVoxel = FMath::Max(0.01, static_cast<double>(CVarMaterialCacheGlobalGridVoxelSize.GetValueOnAnyThread()));
	const int32 RequestedSlots = FMath::Max(1, FMath::RoundToInt32(NewCellSize / (MATERIAL_CACHE_GLOBAL_GRID_SLOT_VOXELS * RequestedVoxel)));
	const uint32 RequestedLog2 = FMath::Clamp(FMath::FloorLog2(static_cast<uint32>(RequestedSlots)), MATERIAL_CACHE_GLOBAL_GRID_MIN_SLOTS_LOG2, MATERIAL_CACHE_GLOBAL_GRID_MAX_SLOTS_LOG2);
	const uint32 NewSlotsLog2 = RequestedLog2 - (RequestedLog2 % MATERIAL_CACHE_GLOBAL_GRID_NODE_LOG2);

	const bool bNewContest = CVarMaterialCacheGlobalGridContest.GetValueOnAnyThread() != 0;
	if (bNewContest != bContest)
	{
		bContest = bNewContest;
		MarkAllDirty();
	}

	const bool bNewFisherContest = CVarMaterialCacheGlobalGridFisherContest.GetValueOnAnyThread() != 0;
	if (bNewFisherContest != bFisherContest)
	{
		bFisherContest = bNewFisherContest;
		MarkAllDirty();
	}

	const bool bNewBoundaryTest = CVarMaterialCacheGlobalGridBoundaryTest.GetValueOnAnyThread() != 0;
	if (bNewBoundaryTest != bBoundaryTest)
	{
		bBoundaryTest = bNewBoundaryTest;
		MarkAllDirty();
	}

	const bool bNewWideEntries = CVarMaterialCacheGlobalGridWideEntries.GetValueOnAnyThread() != 0;
	if (bNewWideEntries != bWideEntries)
	{
		bWideEntries = bNewWideEntries;
		MarkAllDirty();
	}

	const bool bNewStartNodes = CVarMaterialCacheGlobalGridStartNodes.GetValueOnAnyThread() != 0;
	if (bNewStartNodes != bStartNodes)
	{
		bStartNodes = bNewStartNodes;

		for (TSparseArray<FInstance>::TIterator It(Instances); It; ++It)
		{
			PrepareInstance(*It);
		}

		MarkAllDirty();
	}

	if (NewCellSize == CellSize && NewResolution == Resolution && NewSlotsLog2 == SlotsPerCellLog2)
	{
		return false;
	}

	CellSize         = NewCellSize;
	Resolution       = NewResolution;
	SlotsPerCellLog2 = NewSlotsLog2;
	Levels           = SlotsPerCellLog2 / MATERIAL_CACHE_GLOBAL_GRID_NODE_LOG2;
	SlotSize         = CellSize / static_cast<double>(1u << SlotsPerCellLog2);
	VoxelSize        = SlotSize / MATERIAL_CACHE_GLOBAL_GRID_SLOT_VOXELS;
	bPhaseAdopted = false;
	bOriginPlaced = false;

	for (TSparseArray<FInstance>::TIterator It(Instances); It; ++It)
	{
		PrepareInstance(*It);
	}

	MarkAllDirty();
	return true;
}

FIntVector FMaterialCacheGlobalFieldGrid::QuantizePhase(const FVector& InPhase)
{
	return QuantizeVector(InPhase, MATERIAL_CACHE_GLOBAL_GRID_PHASE_QUANTUM);
}

FVector FMaterialCacheGlobalFieldGrid::GetPhaseOf(const FBox& Bounds) const
{
	FVector Out;
	for (int32 i = 0; i < 3; i++)
	{
		const double Wrapped = FMath::Fmod(Bounds.Min[i], CellSize);
		Out[i] = Wrapped < 0.0 ? Wrapped + CellSize : Wrapped;
	}

	return Out;
}

bool FMaterialCacheGlobalFieldGrid::ChoosePhase()
{
	TMap<FIntVector, int64> Votes;

	for (TSparseArray<FInstance>::TConstIterator It(Instances); It; ++It)
	{
		FIntVector Min;
		FIntVector Max;
		
		if (!GetCellRange(It->Bounds, Min, Max))
		{
			continue;
		}

		const int64 Covered =
			static_cast<int64>(Max.X - Min.X + 1) *
			static_cast<int64>(Max.Y - Min.Y + 1) *
			static_cast<int64>(Max.Z - Min.Z + 1);

		Votes.FindOrAdd(QuantizePhase(GetPhaseOf(It->Bounds))) += Covered;
	}

	FIntVector BestKey = FIntVector::ZeroValue;
	int64 BestVotes = 0;

	for (const TPair<FIntVector, int64>& It : Votes)
	{
		if (It.Value > BestVotes)
		{
			BestVotes = It.Value;
			BestKey   = It.Key;
		}
	}

	if (BestVotes == 0)
	{
		return false;
	}

	if (bPhaseAdopted)
	{
		const int64* Current = Votes.Find(PhaseKey);
		const int64 CurrentVotes = Current ? *Current : 0;

		if (BestKey == PhaseKey || BestVotes < CurrentVotes * MATERIAL_CACHE_GLOBAL_GRID_PHASE_SWITCH_FACTOR)
		{
			return false;
		}

		UE_LOGF(LogRenderer, Display,
			"Material cache global field grid: lattice %d %d %d (%lld cells) yields to %d %d %d (%lld cells)",
			PhaseKey.X, PhaseKey.Y, PhaseKey.Z, CurrentVotes,
			BestKey.X, BestKey.Y, BestKey.Z, BestVotes
		);
	}

	PhaseKey      = BestKey;
	Phase         = FVector(BestKey) * MATERIAL_CACHE_GLOBAL_GRID_PHASE_QUANTUM;
	bPhaseAdopted = true;

	return true;
}

void FMaterialCacheGlobalFieldGrid::SetViewOrigin(const FVector& InViewOrigin)
{
	ViewOrigin = InViewOrigin;
	ApplySettings();

	const int32 Half = static_cast<int32>(Resolution / 2);

	FIntVector NewOriginCell;
	for (int32 i = 0; i < 3; i++)
	{
		NewOriginCell[i] = FMath::FloorToInt32((ViewOrigin[i] - Phase[i]) / CellSize) - Half;
	}

	// Changed?
	if (bOriginPlaced && NewOriginCell == OriginCell)
	{
		return;
	}

	// TODO: We just need to relocate, no need to dirty everything!
	OriginCell    = NewOriginCell;
	Origin        = Phase + FVector(OriginCell) * CellSize;
	bOriginPlaced = true;
	MarkAllDirty();
}

bool FMaterialCacheGlobalFieldGrid::GetCellRange(const FBox& Bounds, FIntVector& OutMin, FIntVector& OutMax) const
{
	if (!Bounds.IsValid || Resolution == 0)
	{
		return false;
	}

	const FVector RelMin = (Bounds.Min - Origin) / CellSize;
	const FVector RelMax = (Bounds.Max - Origin) / CellSize;

	const int32 Last = static_cast<int32>(Resolution) - 1;

	OutMin = FIntVector(
		FMath::Clamp(FMath::FloorToInt32(RelMin.X), 0, Last),
		FMath::Clamp(FMath::FloorToInt32(RelMin.Y), 0, Last),
		FMath::Clamp(FMath::FloorToInt32(RelMin.Z), 0, Last)
	);

	OutMax = FIntVector(
		FMath::Clamp(FMath::FloorToInt32(RelMax.X), 0, Last),
		FMath::Clamp(FMath::FloorToInt32(RelMax.Y), 0, Last),
		FMath::Clamp(FMath::FloorToInt32(RelMax.Z), 0, Last)
	);

	return RelMax.X >= 0.0 && RelMax.Y >= 0.0 && RelMax.Z >= 0.0
		&& RelMin.X <= static_cast<double>(Resolution)
		&& RelMin.Y <= static_cast<double>(Resolution)
		&& RelMin.Z <= static_cast<double>(Resolution);
}

FBox FMaterialCacheGlobalFieldGrid::LatticeCellBox(const FIntVector& Cell) const
{
	const FVector Min = Phase + FVector(Cell) * CellSize;

	return FBox(Min, Min + FVector(CellSize));
}

void FMaterialCacheGlobalFieldGrid::PrepareInstance(FInstance& Instance) const
{
	const FMaterialCacheFieldData& Field = *Instance.Field;
	const FVector FieldCellSize = FVector(1.0) / (FVector(Field.Desc.InvExtent) * FVector(Field.Desc.CellGrid));
	const FVector CellZero = WorldOfFieldCell(Field, FVector::ZeroVector, FVector::ZeroVector) - Phase;

	bool bAligned = Field.LocalToWorld.GetRotation().IsIdentity(1e-4f) && Field.LocalToWorld.GetScale3D().Equals(FVector::OneVector, 1e-4);

	// Field cells one or a power of two slots wide, on the slot lattice
	const double SlotsPerCell = FieldCellSize.X / SlotSize;
	const uint32 MaxShift     = bStartNodes ? MATERIAL_CACHE_GLOBAL_GRID_INSTANCE_MAX_SHIFT : 0u;
	const uint32 Shift        = FMath::Clamp<uint32>(FMath::FloorLog2(static_cast<uint32>(FMath::Max(SlotsPerCell, 1.0) + MATERIAL_CACHE_GLOBAL_GRID_ALIGN_TOLERANCE)), 0u, MaxShift);
	const double CellWidth    = SlotSize * static_cast<double>(1u << Shift);

	for (int32 i = 0; i < 3 && bAligned; i++)
	{
		const double SizeError   = FMath::Abs(FieldCellSize[i] - CellWidth) / CellWidth;
		const double OriginCells = CellZero[i] / SlotSize;
		const double OriginError = FMath::Abs(OriginCells - FMath::RoundToDouble(OriginCells));

		bAligned = SizeError <= MATERIAL_CACHE_GLOBAL_GRID_ALIGN_TOLERANCE && OriginError <= MATERIAL_CACHE_GLOBAL_GRID_ALIGN_TOLERANCE;
	}

	Instance.bAligned     = bAligned;
	Instance.AlignedShift = static_cast<uint8>(bAligned ? Shift : 0u);
}

bool FMaterialCacheGlobalFieldGrid::MakeWideEntry(const FInstance& Instance, const FIntVector& Cell, FUintVector4& OutEntry) const
{
	const FMaterialCacheFieldData& Field = *Instance.Field;
	const FMaterialCacheFieldDesc& Desc  = Field.Desc;

	// Translated sparse fields of cubic cells, small enough to address
	if (!bWideEntries
		|| Desc.Storage != EMaterialCacheFieldStorage::Sparse
		|| !Field.LocalToWorld.GetRotation().IsIdentity(GMaterialCacheGlobalGridWideRotationTolerance)
		|| !Field.LocalToWorld.GetScale3D().Equals(FVector::OneVector, GMaterialCacheGlobalGridWideScaleTolerance)
		|| Desc.CellGrid.GetMax() >= (1 << MATERIAL_CACHE_GLOBAL_GRID_WIDE_GRID_BITS))
	{
		return false;
	}

	const FVector FieldCellSize = FVector(1.0) / (FVector(Desc.InvExtent) * FVector(Desc.CellGrid));
	const double  CellWidth     = FieldCellSize.X;
	const double  Scale         = CellSize / CellWidth;

	if (!FMath::IsNearlyEqual(FieldCellSize.Y, CellWidth, CellWidth * GMaterialCacheGlobalGridWideCubicTolerance)
		|| !FMath::IsNearlyEqual(FieldCellSize.Z, CellWidth, CellWidth * GMaterialCacheGlobalGridWideCubicTolerance)
		|| Scale < 1.0)
	{
		return false;
	}

	// Scale as a short float
	uint32 Exponent = FMath::FloorLog2(static_cast<uint32>(Scale));
	uint32 Mantissa = static_cast<uint32>(FMath::RoundToDouble((Scale / static_cast<double>(1u << Exponent) - 1.0) * static_cast<double>(1u << MATERIAL_CACHE_GLOBAL_GRID_WIDE_SCALE_MANTISSA_BITS)));

	if (Mantissa == (1u << MATERIAL_CACHE_GLOBAL_GRID_WIDE_SCALE_MANTISSA_BITS))
	{
		Mantissa = 0;
		Exponent++;
	}

	if (Exponent > MATERIAL_CACHE_GLOBAL_GRID_WIDE_SCALE_MAX_EXPONENT)
	{
		return false;
	}

	FMaterialCacheFieldProvider::FTableOffsets Tables;
	if (!FMaterialCacheFieldProvider::Get().GetTableOffsets(Field.Guid, Tables))
	{
		return false;
	}

	// The tag slot leads the table, so the base is never zero
	const uint32 SlotBase = Tables.LeafSlots / MATERIAL_CACHE_FIELD_LEAF_UINT4S;
	if (SlotBase == 0 || SlotBase >= (1u << MATERIAL_CACHE_GLOBAL_GRID_WIDE_SLOT_BITS))
	{
		return false;
	}

	// Offsets in field cells from the root cell's min corner, with the fraction bits the range leaves
	const uint32  Range        = FMath::Max(static_cast<uint32>(FMath::CeilToDouble(Scale)), static_cast<uint32>(Desc.CellGrid.GetMax()));
	const int32   IntegerBits  = static_cast<int32>(FMath::FloorLog2(Range)) + 2;
	const int32   Shift        = FMath::Clamp(static_cast<int32>(MATERIAL_CACHE_GLOBAL_GRID_WIDE_OFFSET_BITS) - IntegerBits - static_cast<int32>(MATERIAL_CACHE_GLOBAL_GRID_WIDE_OFFSET_MIN_FRACTION), 0, (1 << MATERIAL_CACHE_GLOBAL_GRID_WIDE_SHIFT_BITS) - 1);
	const double  FractionUnit = static_cast<double>(1u << (MATERIAL_CACHE_GLOBAL_GRID_WIDE_OFFSET_MIN_FRACTION + Shift));
	const FVector Offset       = (LatticeCellBox(Cell).Min - Field.LocalToWorld.TransformPosition(FVector(Desc.Offset))) / CellWidth;

	const uint32 OffsetMask = (1u << MATERIAL_CACHE_GLOBAL_GRID_WIDE_OFFSET_BITS) - 1u;
	const uint32 SlotLowMask = (1u << MATERIAL_CACHE_GLOBAL_GRID_WIDE_SLOT_LOW_BITS) - 1u;

	uint32 Axes[3];
	for (int32 i = 0; i < 3; i++)
	{
		const int64 Fixed = FMath::RoundToInt64(Offset[i] * FractionUnit);
		if (FMath::Abs(Fixed) >= (1ll << (MATERIAL_CACHE_GLOBAL_GRID_WIDE_OFFSET_BITS - 1)))
		{
			return false;
		}

		Axes[i] = (static_cast<uint32>(Fixed) & OffsetMask)
			| (static_cast<uint32>(Desc.CellGrid[i]) << MATERIAL_CACHE_GLOBAL_GRID_WIDE_GRID_SHIFT)
			| (((SlotBase >> (i * MATERIAL_CACHE_GLOBAL_GRID_WIDE_SLOT_LOW_BITS)) & SlotLowMask) << MATERIAL_CACHE_GLOBAL_GRID_WIDE_SLOT_LOW_SHIFT);
	}

	// Contests never reach the root, their code marks the wide entry there
	OutEntry.X = (MATERIAL_CACHE_GLOBAL_GRID_KIND_CONTEST << MATERIAL_CACHE_GLOBAL_GRID_KIND_SHIFT)
		| ((SlotBase >> (3 * MATERIAL_CACHE_GLOBAL_GRID_WIDE_SLOT_LOW_BITS)) << MATERIAL_CACHE_GLOBAL_GRID_WIDE_SLOT_HIGH_SHIFT)
		| (static_cast<uint32>(Shift) << MATERIAL_CACHE_GLOBAL_GRID_WIDE_SHIFT_SHIFT)
		| (Exponent << MATERIAL_CACHE_GLOBAL_GRID_WIDE_SCALE_MANTISSA_BITS)
		| Mantissa;
	OutEntry.Y = Axes[0];
	OutEntry.Z = Axes[1];
	OutEntry.W = Axes[2];
	return true;
}

void FMaterialCacheGlobalFieldGrid::AddHostCell(FBuildCells& Cells, const FIntVector& Cell, const FUintVector4& Entry) const
{
	const FIntVector Rel = Cell - OriginCell;

	Cells.HostCells.Add(FUintVector4(static_cast<uint32>((Rel.Z * static_cast<int32>(Resolution) + Rel.Y) * static_cast<int32>(Resolution) + Rel.X), 0u, 0u, 0u));
	Cells.HostCells.Add(Entry);
}

void FMaterialCacheGlobalFieldGrid::ReportInstances() const
{
	UE_LOGF(LogRenderer, Display, "Material cache global field grid: %d instance(s), origin %ls, cell size %.0f, slot size %.1f", Instances.Num(), *Origin.ToString(), CellSize, SlotSize);

	for (TSparseArray<FInstance>::TConstIterator It(Instances); It; ++It)
	{
		FIntVector CellMin;
		FIntVector CellMax;
		const bool bReached = GetCellRange(It->Bounds, CellMin, CellMax);

		UE_LOGF(
			LogRenderer, Display,
			"  tag %u %ls: bounds %ls to %ls, %ls, %ls, %ls, cells %ls to %ls%ls",
			It->Tag, *It->Field->Guid.ToString(), *It->Bounds.Min.ToString(), *It->Bounds.Max.ToString(),
			It->Field->Desc.Storage == EMaterialCacheFieldStorage::Sparse ? TEXT("sparse") : TEXT("dense"),
			It->bResident ? TEXT("resident") : TEXT("not resident"),
			It->bAligned ? *FString::Printf(TEXT("aligned, %u slot(s) per cell"), 1u << It->AlignedShift) : TEXT("unaligned"),
			*CellMin.ToString(), *CellMax.ToString(), bReached ? TEXT("") : TEXT(" (outside the grid)")
		);
	}
}

uint32 FMaterialCacheGlobalFieldGrid::GrownCapacity(uint32 Demand)
{
	const uint32 Wanted = Demand + Demand / MATERIAL_CACHE_GLOBAL_GRID_GROWTH_DIVISOR + 1;
	const uint32 Step   = 1u << FMath::Max<int32>(static_cast<int32>(FMath::FloorLog2(Wanted)) - 2, 0);
	return FMath::DivideAndRoundUp(Wanted, Step) * Step;
}

void FMaterialCacheGlobalFieldGrid::ShrinkPoolsToDemand(const FUintVector4& Demand)
{
	WalkCapacity = FMath::Min(WalkCapacity, FMath::Max(MATERIAL_CACHE_GLOBAL_GRID_MIN_WALK, GrownCapacity(Demand.W)));

	const uint32 Nodes    = FMath::Min(NodeCapacity, FMath::Max(MATERIAL_CACHE_GLOBAL_GRID_MIN_NODES, GrownCapacity(Demand.X)));
	const uint32 Contests = FMath::Min(ContestCapacity, FMath::Max(MATERIAL_CACHE_GLOBAL_GRID_MIN_CONTESTS, GrownCapacity(Demand.Y)));
	const uint32 Leaves   = FMath::Min(LeafCapacity, FMath::Max(MATERIAL_CACHE_GLOBAL_GRID_MIN_LEAVES, GrownCapacity(Demand.Z)));

	// Content?
	if (Nodes == NodeCapacity && Contests == ContestCapacity && Leaves == LeafCapacity)
	{
		return;
	}

	UE_LOGF(
		LogRenderer, Display,
		"Material cache global field grid: full rebuilds needed at most %u of %u nodes, %u of %u contest records and %u of %u leaves over the trim window; shrinking to %u, %u and %u and rebuilding",
		Demand.X, NodeCapacity, Demand.Y, ContestCapacity, Demand.Z, LeafCapacity, Nodes, Contests, Leaves
	);

	NodeCapacity    = Nodes;
	ContestCapacity = Contests;
	LeafCapacity    = Leaves;

	bAwaitingFull = true;
	MarkAllDirty();
}

void FMaterialCacheGlobalFieldGrid::Register(const TSharedPtr<const FMaterialCacheFieldData>& Field)
{
	if (!Field.IsValid() || Field->PrimitiveTagOffset == MATERIAL_CACHE_FIELD_INVALID_TAG || Registered.Contains(Field->Guid))
	{
		return;
	}

	// TODO: Associate with primitive, not just field
	FInstance Instance;
	Instance.Field     = Field;
	Instance.Bounds    = GetMaterialCacheFieldWorldBounds(*Field);
	Instance.Tag       = static_cast<uint16>(Field->PrimitiveTagOffset);
	Instance.PeerGroup = Field->PeerGroup;
	PrepareInstance(Instance);

	FMaterialCacheFieldProvider::FTableOffsets TableOffsets;
	Instance.bResident = FMaterialCacheFieldProvider::Get().GetTableOffsets(Field->Guid, TableOffsets);

	MarkDirty(Instance.Bounds);
	Registered.Add(Field->Guid, Instances.Add(MoveTemp(Instance)));
}

void FMaterialCacheGlobalFieldGrid::SyncResidency()
{
	FMaterialCacheFieldProvider& Provider = FMaterialCacheFieldProvider::Get();

	const uint32 Generation = Provider.GetResidencyGeneration();
	if (Generation == SeenResidencyGeneration)
	{
		return;
	}

	SeenResidencyGeneration = Generation;

	// Fields that arrived or left the atlas since the last build redo their cells
	for (TSparseArray<FInstance>::TIterator It(Instances); It; ++It)
	{
		FMaterialCacheFieldProvider::FTableOffsets TableOffsets;
		const bool bResident = Provider.GetTableOffsets(It->Field->Guid, TableOffsets);

		if (bResident != It->bResident)
		{
			It->bResident = bResident;
			MarkDirty(It->Bounds);
		}
	}
}

void FMaterialCacheGlobalFieldGrid::Unregister(const TSharedPtr<const FMaterialCacheFieldData>& Field)
{
	if (!Field.IsValid())
	{
		return;
	}

	int32 Index = INDEX_NONE;
	if (!Registered.RemoveAndCopyValue(Field->Guid, Index))
	{
		return;
	}

	MarkDirty(Instances[Index].Bounds);
	Instances.RemoveAt(Index);
}

void FMaterialCacheGlobalFieldGrid::MarkDirty(const FBox& Bounds)
{
	if (bFullRebuild)
	{
		return;
	}

	FIntVector Min;
	FIntVector Max;
	if (!bOriginPlaced || !GetCellRange(Bounds, Min, Max))
	{
		return;
	}

	// Mark root cells dirty
	for (int32 z = Min.Z; z <= Max.Z; z++)
	{
		for (int32 y = Min.Y; y <= Max.Y; y++)
		{
			for (int32 x = Min.X; x <= Max.X; x++)
			{
				DirtyCells.Add(OriginCell + FIntVector(x, y, z));
			}
		}
	}
}

void FMaterialCacheGlobalFieldGrid::MarkAllDirty()
{
	bFullRebuild = true;
	DirtyCells.Reset();
}

void FMaterialCacheGlobalFieldGrid::Update(FRDGBuilder& GraphBuilder)
{
	SCOPE_CYCLE_COUNTER(STAT_MaterialCache_GridUpdate);

	// The build shaders are SM6 only
	if (!IsFeatureLevelSupported(GMaxRHIShaderPlatform, ERHIFeatureLevel::SM6))
	{
		return;
	}
	
	// Always apply
	ApplySettings();
	PollReadback();

	// Keep voting on a new phase
	if (ChoosePhase())
	{
		bOriginPlaced = false;
		SetViewOrigin(ViewOrigin);

		// Setup with new phase
		for (TSparseArray<FInstance>::TIterator It(Instances); It; ++It)
		{
			PrepareInstance(*It);
		}

		MarkAllDirty();
	}

	// Debug
	if (CVarMaterialCacheGlobalGridRebuildEveryFrame.GetValueOnRenderThread() != 0)
	{
		MarkAllDirty();
	}

	// Release if nothing registered
	if (Instances.Num() == 0)
	{
		ReleasePools();
	}
	else if ((bFullRebuild || !DirtyCells.IsEmpty()) && bOriginPlaced)
	{
		Build(GraphBuilder);
	}

	UpdateStats();
}

ERDGPassFlags FMaterialCacheGlobalFieldGrid::BuildPassFlags() const
{
	return bAsyncBuild ? ERDGPassFlags::AsyncCompute : ERDGPassFlags::Compute;
}

void FMaterialCacheGlobalFieldGrid::SyncBeforeConsumers(FRDGBuilder& GraphBuilder)
{
	if (!bSyncPending)
	{
		return;
	}

	bSyncPending = false;

	AddBarrierPass(GraphBuilder, ERDGPassFlags::Compute | ERDGPassFlags::NeverCull, FRDGBufferAccessArray{
		FRDGBufferAccess(GraphBuilder.RegisterExternalBuffer(GridBuffer), ERHIAccess::SRVMask),
		FRDGBufferAccess(GraphBuilder.RegisterExternalBuffer(NodesBuffer), ERHIAccess::SRVMask),
		FRDGBufferAccess(GraphBuilder.RegisterExternalBuffer(ContestsBuffer), ERHIAccess::SRVMask),
		FRDGBufferAccess(GraphBuilder.RegisterExternalBuffer(LeavesBuffer), ERHIAccess::SRVMask) });
}

void FMaterialCacheGlobalFieldGrid::AddArgsPass(FRDGBuilder& GraphBuilder, const FMaterialCacheGlobalFieldGridBuildParameters& Common, const FBuildPasses& Passes, uint32 CountSlot, uint32 BaseInSlot, uint32 TotalSlot, uint32 CountClamp, uint32 CountBias, uint32 ElementsPerGroup, uint32 ArgSlot)
{
	FMaterialCacheGlobalFieldGridBuildParameters* Parameters = AllocBuildParameters(GraphBuilder, Common, nullptr);
	Parameters->IndirectArgs     = Passes.IndirectArgsUAV;
	Parameters->CountSlot        = CountSlot;
	Parameters->BaseInSlot       = BaseInSlot;
	Parameters->TotalSlot        = TotalSlot;
	Parameters->CountClamp       = CountClamp;
	Parameters->CountBias        = CountBias;
	Parameters->ElementsPerGroup = ElementsPerGroup;
	Parameters->ArgSlot          = ArgSlot;

	TShaderMapRef<FMaterialCacheGlobalFieldGridArgsCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Args"), BuildPassFlags(), Shader, Parameters, FIntVector(1, 1, 1));
}

bool FMaterialCacheGlobalFieldGrid::EnsurePools()
{
	bool bRecreated = false;

	const uint32 CellCount = Resolution * Resolution * Resolution;
	if (!GridBuffer.IsValid() || GridBuffer->Desc.NumElements != CellCount)
	{
		GridBuffer = AllocatePooledBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector4), CellCount), TEXT("MaterialCache.GlobalFieldGrid"));
		bRecreated = true;
	}

	const uint32 NodeUints = NodeCapacity * MATERIAL_CACHE_GLOBAL_GRID_NODE_SLOTS;
	if (!NodesBuffer.IsValid() || NodesBuffer->Desc.NumElements != NodeUints)
	{
		NodesBuffer = AllocatePooledBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), NodeUints), TEXT("MaterialCache.GlobalFieldGridNodes"));
		bRecreated = true;
	}

	if (!ContestsBuffer.IsValid() || ContestsBuffer->Desc.NumElements != ContestCapacity)
	{
		ContestsBuffer = AllocatePooledBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector2), ContestCapacity), TEXT("MaterialCache.GlobalFieldGridContests"));
		bRecreated = true;
	}

	if (!LeavesBuffer.IsValid() || LeavesBuffer->Desc.NumElements != LeafCapacity)
	{
		LeavesBuffer = AllocatePooledBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector2), LeafCapacity), TEXT("MaterialCache.GlobalFieldGridLeaves"));
		bRecreated = true;
	}

	if (!CountersBuffer.IsValid())
	{
		CountersBuffer = AllocatePooledBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), MATERIAL_CACHE_GLOBAL_GRID_COUNTERS), TEXT("MaterialCache.GlobalFieldGrid.Counters"));
		bRecreated = true;
	}

	return bRecreated;
}

void FMaterialCacheGlobalFieldGrid::ReleasePools()
{
	GridBuffer     = nullptr;
	NodesBuffer    = nullptr;
	ContestsBuffer = nullptr;
	LeavesBuffer   = nullptr;
	CountersBuffer = nullptr;

	GridSRV     = nullptr;
	NodesSRV    = nullptr;
	ContestsSRV = nullptr;
	LeavesSRV   = nullptr;

	CountersReadback.Reset();
	bReadbackPending = false;
	bAwaitingFull    = false;
	bCompacting      = false;
	bSyncPending      = false;

	WalkCapacity    = MATERIAL_CACHE_GLOBAL_GRID_MIN_WALK;
	NodeCapacity    = MATERIAL_CACHE_GLOBAL_GRID_MIN_NODES;
	ContestCapacity = MATERIAL_CACHE_GLOBAL_GRID_MIN_CONTESTS;
	LeafCapacity    = MATERIAL_CACHE_GLOBAL_GRID_MIN_LEAVES;

	BuiltNodes    = 0;
	BuiltContests = 0;
	BuiltLeaves   = 0;
	BuiltWalk     = 0;

	bHavePeak = false;

	LastBuildCells = 0;
	LastHostCells  = 0;
	LastPlacements = 0;
	LastCandidates = 0;
	UploadBytes    = 0;

	CellStates.Reset();
	MarkAllDirty();
}

FMaterialCacheGlobalFieldGrid::FBuildBatch FMaterialCacheGlobalFieldGrid::BeginBuild()
{
	FBuildBatch Batch;
	Batch.bFull  = bFullRebuild;
	bFullRebuild = false;

	// If any recreate, recompute fully
	// TODO: Don't need to, can migrate
	if (EnsurePools())
	{
		MarkAllDirty();
	}

	bAsyncBuild = CVarMaterialCacheGlobalGridAsyncCompute.GetValueOnRenderThread() != 0;

	Batch.Cells = MoveTemp(DirtyCells);
	DirtyCells.Reset();

	if (Batch.bFull && bCompacting)
	{
		UE_LOGF(
			LogRenderer, Display,
			"Material cache global field grid: compacting; an incremental build filled a pool (tails %u nodes of %u, %u contests of %u, %u leaves of %u), rebuilding all %d reached cell(s) after %u builds",
			BuiltNodes, NodeCapacity, BuiltContests, ContestCapacity, BuiltLeaves, LeafCapacity, CellStates.Num(), RebuildCount
		);

		bCompacting = false;
	}

	// If full, throw away
	if (Batch.bFull)
	{
		Batch.Cells.Reset();
		CellStates.Reset();

		return Batch;
	}

	for (TSet<FIntVector>::TIterator It(Batch.Cells); It; ++It)
	{
		const FIntVector Rel = *It - OriginCell;

		// Now out of bounds?
		if (Rel.GetMin() < 0 || Rel.GetMax() >= static_cast<int32>(Resolution))
		{
			It.RemoveCurrent();
		}
	}

	return Batch;
}

bool FMaterialCacheGlobalFieldGrid::BatchTouches(const FBuildBatch& Batch, const FIntVector& CellMin, const FIntVector& CellMax) const
{
	if (Batch.bFull)
	{
		return true;
	}

	for (const FIntVector& Cell : Batch.Cells)
	{
		const FIntVector Rel = Cell - OriginCell;
		if (Rel.X >= CellMin.X && Rel.X <= CellMax.X && Rel.Y >= CellMin.Y && Rel.Y <= CellMax.Y && Rel.Z >= CellMin.Z && Rel.Z <= CellMax.Z)
		{
			return true;
		}
	}

	return false;
}

FMaterialCacheGlobalFieldGrid::FPlacementKey FMaterialCacheGlobalFieldGrid::MakePlacementKey(const FInstance& Instance)
{
	const FMaterialCacheFieldData& Field = *Instance.Field;
	const FQuat Rotation = Field.LocalToWorld.GetRotation();

	FPlacementKey Key;
	Key.Guid        = Field.Guid;
	Key.Translation = QuantizeVector(Field.LocalToWorld.GetTranslation(), MATERIAL_CACHE_GLOBAL_GRID_PLACEMENT_TRANSLATION_QUANTUM);
	Key.Scale       = QuantizeVector(Field.LocalToWorld.GetScale3D(), MATERIAL_CACHE_GLOBAL_GRID_PLACEMENT_SCALE_QUANTUM);
	Key.PeerGroup   = Instance.PeerGroup;
	Key.Tag         = Instance.Tag;
	Key.Rotation    = FIntVector4(
		FMath::RoundToInt32(Rotation.X / MATERIAL_CACHE_GLOBAL_GRID_PLACEMENT_ROTATION_QUANTUM),
		FMath::RoundToInt32(Rotation.Y / MATERIAL_CACHE_GLOBAL_GRID_PLACEMENT_ROTATION_QUANTUM),
		FMath::RoundToInt32(Rotation.Z / MATERIAL_CACHE_GLOBAL_GRID_PLACEMENT_ROTATION_QUANTUM),
		FMath::RoundToInt32(Rotation.W / MATERIAL_CACHE_GLOBAL_GRID_PLACEMENT_ROTATION_QUANTUM));

	return Key;
}

FMaterialCacheGlobalFieldGrid::FBuildPlacements FMaterialCacheGlobalFieldGrid::GatherPlacements(const FBuildBatch& Batch) const
{
	FMaterialCacheFieldProvider& Provider = FMaterialCacheFieldProvider::Get();

	FBuildPlacements Out;
	TSet<FPlacementKey> Keys;

	for (TSparseArray<FInstance>::TConstIterator It(Instances); It; ++It)
	{
		const FInstance& Instance = *It;
		const FMaterialCacheFieldData& Field = *Instance.Field;

		// Relevant?
		FIntVector CellMin;
		FIntVector CellMax;
		if (!GetCellRange(Instance.Bounds, CellMin, CellMax) || !BatchTouches(Batch, CellMin, CellMax))
		{
			continue;
		}

		// Placed yet?
		FMaterialCacheFieldProvider::FTableOffsets TableOffsets;
		if (!Provider.GetTableOffsets(Field.Guid, TableOffsets))
		{
			continue;
		}

		// Already added?
		bool bKnown = false;
		Keys.Add(MakePlacementKey(Instance), &bKnown);
		if (bKnown)
		{
			continue;
		}

		if (static_cast<uint32>(Out.List.Num()) >= MATERIAL_CACHE_GLOBAL_GRID_MAX_PLACEMENTS)
		{
			UE_LOGF(LogRenderer, Error, "Material cache global field grid: more than %u distinct placements, the rest are left out of the build", MATERIAL_CACHE_GLOBAL_GRID_MAX_PLACEMENTS);
			break;
		}

		FPlacement& Placement = Out.List.AddDefaulted_GetRef();
		Placement.Instance = &Instance;

		UE::HLSL::FMaterialCacheGlobalGridInstanceClaim& Claim = Out.Claims.AddDefaulted_GetRef();
		UE::HLSL::FMaterialCacheGlobalGridInstanceIdentity& Identity = Out.Identities.AddDefaulted_GetRef();
		UE::HLSL::FMaterialCacheGlobalGridInstancePlacement& Rows = Out.Rows.AddDefaulted_GetRef();

		WriteAffineRows(
			FieldCellOfWorld(Field, Origin, FVector::ZeroVector),
			FieldCellOfWorld(Field, Origin, FVector::XAxisVector),
			FieldCellOfWorld(Field, Origin, FVector::YAxisVector),
			FieldCellOfWorld(Field, Origin, FVector::ZAxisVector),
			&Claim.WorldToCellRow0
		);

		WriteAffineRows(
			WorldOfFieldCell(Field, Origin, FVector::ZeroVector),
			WorldOfFieldCell(Field, Origin, FVector::XAxisVector),
			WorldOfFieldCell(Field, Origin, FVector::YAxisVector),
			WorldOfFieldCell(Field, Origin, FVector::ZAxisVector),
			&Rows.CellToWorldRow0
		);

		Claim.PackedCellGrid      = PackCellGrid(Field.Desc.CellGrid);
		Claim.OccupancyOffset     = TableOffsets.Mips;
		Claim.MipCount            = static_cast<uint32>(GetMaterialCacheFieldMipLevelCount(Field.Desc.CellGrid));
		Claim.Flags               = Field.Desc.Storage == EMaterialCacheFieldStorage::Sparse ? MATERIAL_CACHE_GLOBAL_GRID_CLAIM_SPARSE : 0u;
		Claim.MomentsBlocksOffset = TableOffsets.Blocks;
		Claim.MomentsOffset       = TableOffsets.Moments;
		Claim.LeafSlotsOffset     = TableOffsets.LeafSlots;

		Identity.TagAndFlags = Instance.Tag
			| ((Instance.bAligned ? MATERIAL_CACHE_GLOBAL_GRID_INSTANCE_ALIGNED : 0u) << MATERIAL_CACHE_GLOBAL_GRID_IDENTITY_FLAGS_SHIFT)
			| (static_cast<uint32>(Instance.AlignedShift) << (MATERIAL_CACHE_GLOBAL_GRID_IDENTITY_FLAGS_SHIFT + MATERIAL_CACHE_GLOBAL_GRID_INSTANCE_SHIFT_SHIFT));
		Identity.PeerGroup   = Instance.PeerGroup;
	}

	return Out;
}

FMaterialCacheGlobalFieldGrid::FBuildCells FMaterialCacheGlobalFieldGrid::GatherCellCandidates(const FBuildBatch& Batch, const TArray<FPlacement>& Placements) const
{
	FBuildCells Out;

	for (int32 PlacementIndex = 0; PlacementIndex < Placements.Num(); PlacementIndex++)
	{
		const FInstance& Instance = *Placements[PlacementIndex].Instance;

		// Get cells that matter
		FIntVector CellMin;
		FIntVector CellMax;
		if (!GetCellRange(Instance.Bounds, CellMin, CellMax))
		{
			continue;
		}

		for (int32 z = CellMin.Z; z <= CellMax.Z; z++)
		{
			for (int32 y = CellMin.Y; y <= CellMax.Y; y++)
			{
				for (int32 x = CellMin.X; x <= CellMax.X; x++)
				{
					const FIntVector Cell = OriginCell + FIntVector(x, y, z);
					if (Batch.bFull || Batch.Cells.Contains(Cell))
					{
						Out.Lists.FindOrAdd(Cell).Add({ 
							static_cast<uint32>(PlacementIndex),
							OverlapVolume(Instance.Bounds, LatticeCellBox(Cell)),
							Instance.Tag
						});
					}
				}
			}
		}
	}

	return Out;
}

void FMaterialCacheGlobalFieldGrid::RankCells(const FBuildBatch& Batch, const TArray<FPlacement>& Placements, FBuildCells& Cells)
{
	for (const FIntVector& Cell : Batch.Cells)
	{
		if (!Cells.Lists.Contains(Cell))
		{
			CellStates.Remove(Cell);
			AddHostCell(Cells, Cell, FUintVector4(MATERIAL_CACHE_GLOBAL_GRID_NONE));
		}
	}

	// Sort keys, make sure placements get the same order
	TArray<FIntVector> BuiltCells;
	Cells.Lists.GenerateKeyArray(BuiltCells);
	BuiltCells.Sort(OrderCells);

	for (const FIntVector& Cell : BuiltCells)
	{
		TArray<FMaterialCacheGlobalFieldGridCandidate>& List = Cells.Lists.FindChecked(Cell);
		List.Sort();

		// Get or create the active state
		FCellState& State = CellStates.FindOrAdd(Cell);
		State.Candidates = List.Num();
		State.LeadTag    = List[0].Tag;

		// If a single tag, we can skip it outright
		bool bOneTag = true;
		for (const FMaterialCacheGlobalFieldGridCandidate& Candidate : List)
		{
			bOneTag = bOneTag && Candidate.Tag == List[0].Tag;
		}

		// Early setter, straight to the owner's slots where it can
		if (bOneTag)
		{
			FUintVector4 Entry;
			if (!MakeWideEntry(*Placements[List[0].Placement].Instance, Cell, Entry))
			{
				Entry = FUintVector4((MATERIAL_CACHE_GLOBAL_GRID_KIND_TAG << MATERIAL_CACHE_GLOBAL_GRID_KIND_SHIFT) | List[0].Tag, 0u, 0u, 0u);
			}

			AddHostCell(Cells, Cell, Entry);
			continue;
		}

		const uint32 Count = FMath::Min(static_cast<uint32>(List.Num()), MATERIAL_CACHE_GLOBAL_GRID_MAX_RANK + 1);
		Cells.Coords.Add(FIntVector4(Cell.X, Cell.Y, Cell.Z, 0));
		Cells.Ranges.Add(FUintVector2(static_cast<uint32>(Cells.Candidates.Num()), Count));

		for (uint32 Rank = 0; Rank < Count; Rank++)
		{
			Cells.Candidates.Add(List[Rank].Placement);
		}
	}
}

FMaterialCacheGlobalFieldGrid::FBuildGraph FMaterialCacheGlobalFieldGrid::CreateBuildGraph(FRDGBuilder& GraphBuilder, const FBuildBatch& Batch, FBuildPlacements& Placements, FBuildCells& Cells)
{
	FMaterialCacheFieldProvider& Provider = FMaterialCacheFieldProvider::Get();
	const FMaterialCacheFieldBindingData FieldBinding = Provider.GetBindingData();

	const uint32 RecordCapacity = FMath::Max(LastBuildCells, 1u) + WalkCapacity;

	if (Placements.Claims.IsEmpty())
	{
		Placements.Claims.AddZeroed();
		Placements.Identities.AddZeroed();
		Placements.Rows.AddZeroed();
	}
	
	if (Cells.Coords.IsEmpty())
	{
		Cells.Coords.Add(FIntVector4(0, 0, 0, 0));
		Cells.Ranges.Add(FUintVector2(0, 0));
	}
	
	if (Cells.Candidates.IsEmpty())
	{
		Cells.Candidates.Add(0);
	}
	
	if (Cells.HostCells.IsEmpty())
	{
		Cells.HostCells.AddZeroed(MATERIAL_CACHE_GLOBAL_GRID_HOST_CELL_UINT4S);
	}

	UploadBytes =
		Placements.Claims.GetAllocatedSize() +
		Placements.Identities.GetAllocatedSize() +
		Placements.Rows.GetAllocatedSize() +
		Cells.Coords.GetAllocatedSize() +
		Cells.Ranges.GetAllocatedSize() +
		Cells.Candidates.GetAllocatedSize() +
		Cells.HostCells.GetAllocatedSize();

	FRDGBufferRef ClaimsBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("MaterialCache.GlobalFieldGrid.InstanceClaims"),
		sizeof(FUintVector4), Placements.Claims.Num() * (sizeof(UE::HLSL::FMaterialCacheGlobalGridInstanceClaim) / sizeof(FUintVector4)),
		Placements.Claims.GetData(), Placements.Claims.Num() * sizeof(UE::HLSL::FMaterialCacheGlobalGridInstanceClaim)
	);
	
	FRDGBufferRef IdentitiesBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("MaterialCache.GlobalFieldGrid.InstanceIdentities"), Placements.Identities);
	FRDGBufferRef PlacementsBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("MaterialCache.GlobalFieldGrid.InstancePlacements"),
		sizeof(FVector4f), Placements.Rows.Num() * (sizeof(UE::HLSL::FMaterialCacheGlobalGridInstancePlacement) / sizeof(FVector4f)),
		Placements.Rows.GetData(), Placements.Rows.Num() * sizeof(UE::HLSL::FMaterialCacheGlobalGridInstancePlacement)
	);
	
	FRDGBufferRef CellCoordsBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("MaterialCache.GlobalFieldGrid.CellCoords"), Cells.Coords);
	FRDGBufferRef CellRangesBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("MaterialCache.GlobalFieldGrid.CellRanges"), Cells.Ranges);
	FRDGBufferRef CandidatesBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("MaterialCache.GlobalFieldGrid.CellCandidates"), Cells.Candidates);
	FRDGBufferRef HostCellsBuffer  = CreateStructuredBuffer(GraphBuilder, TEXT("MaterialCache.GlobalFieldGrid.HostCells"), Cells.HostCells);

	FRDGBufferRef WalkList       = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector2), WalkCapacity), TEXT("MaterialCache.GlobalFieldGrid.WalkList"));
	FRDGBufferRef Records        = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector2), RecordCapacity * MATERIAL_CACHE_GLOBAL_GRID_NODE_SLOTS), TEXT("MaterialCache.GlobalFieldGrid.Records"));
	FRDGBufferRef RecordMeta     = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector4), RecordCapacity), TEXT("MaterialCache.GlobalFieldGrid.RecordMeta"));
	FRDGBufferRef RecordChildren = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), RecordCapacity), TEXT("MaterialCache.GlobalFieldGrid.RecordChildren"));
	FRDGBufferRef RecordSlots    = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FUintVector2), RecordCapacity), TEXT("MaterialCache.GlobalFieldGrid.RecordSlots"));
	FRDGBufferRef RecordArrivals = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32), RecordCapacity), TEXT("MaterialCache.GlobalFieldGrid.RecordArrivals"));
	FRDGBufferRef Nodes        = GraphBuilder.RegisterExternalBuffer(NodesBuffer);
	FRDGBufferRef Contests     = GraphBuilder.RegisterExternalBuffer(ContestsBuffer);
	FRDGBufferRef Leaves       = GraphBuilder.RegisterExternalBuffer(LeavesBuffer);
	FRDGBufferRef GridCells    = GraphBuilder.RegisterExternalBuffer(GridBuffer);
	
	FRDGBufferRef Counters     = GraphBuilder.RegisterExternalBuffer(CountersBuffer);
	FRDGBufferRef IndirectArgs = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDispatchIndirectParameters>(MATERIAL_CACHE_GLOBAL_GRID_ARGS), TEXT("MaterialCache.GlobalFieldGrid.IndirectArgs"));

	FRDGBufferUAVRef CellsUAV        = GraphBuilder.CreateUAV(GridCells);
	FRDGBufferUAVRef IndirectArgsUAV = GraphBuilder.CreateUAV(FRDGBufferUAVDesc(IndirectArgs, PF_R32_UINT));

	if (Batch.bFull)
	{
		AddClearUAVPass(GraphBuilder, CellsUAV, MATERIAL_CACHE_GLOBAL_GRID_NONE, BuildPassFlags());
	}

	FBuildGraph Graph;
	Graph.Counters              = Counters;
	Graph.Passes.IndirectArgs    = IndirectArgs;
	Graph.Passes.IndirectArgsUAV = IndirectArgsUAV;
	
	FRHIShaderResourceView* EmptyStructured = GEmptyStructuredBufferWithUAV->ShaderResourceViewRHI;

	FMaterialCacheGlobalFieldGridBuildParameters& Common = Graph.Common;
	Common.InstanceClaims = GraphBuilder.CreateSRV(ClaimsBuffer);
	Common.InstanceIdentities = GraphBuilder.CreateSRV(IdentitiesBuffer);
	Common.InstancePlacements = GraphBuilder.CreateSRV(PlacementsBuffer);
	Common.CellCoords = GraphBuilder.CreateSRV(CellCoordsBuffer);
	Common.CellRanges = GraphBuilder.CreateSRV(CellRangesBuffer);
	Common.CellCandidates = GraphBuilder.CreateSRV(CandidatesBuffer);
	Common.HostCells = GraphBuilder.CreateSRV(HostCellsBuffer);
	Common.FieldMomentsBlocks = FieldBinding.MomentsBlocksSRV ? FieldBinding.MomentsBlocksSRV : EmptyStructured;
	Common.FieldMoments = FieldBinding.MomentsSRV ? FieldBinding.MomentsSRV : EmptyStructured;
	Common.FieldOccupancyMips = FieldBinding.OccupancyMipsSRV ? FieldBinding.OccupancyMipsSRV : EmptyStructured;
	Common.FieldLeafSlots = FieldBinding.LeafSlotsSRV ? FieldBinding.LeafSlotsSRV : EmptyStructured;
	Common.WalkList = GraphBuilder.CreateUAV(WalkList);
	Common.Records = GraphBuilder.CreateUAV(Records);
	Common.RecordMeta = GraphBuilder.CreateUAV(RecordMeta);
	Common.RecordChildren = GraphBuilder.CreateUAV(RecordChildren);
	Common.RecordSlots = GraphBuilder.CreateUAV(RecordSlots);
	Common.RecordArrivals = GraphBuilder.CreateUAV(RecordArrivals);
	Common.Nodes = GraphBuilder.CreateUAV(Nodes);
	Common.Contests = GraphBuilder.CreateUAV(Contests);
	Common.Leaves = GraphBuilder.CreateUAV(Leaves);
	Common.Cells = CellsUAV;
	Common.Counters = GraphBuilder.CreateUAV(Counters);
	Common.IndirectArgs = nullptr;
	Common.IndirectArgsBuffer = nullptr;
	Common.OriginCell = OriginCell;
	Common.Resolution = Resolution;
	Common.Levels = Levels;
	Common.Depth = 0;
	Common.CellCount = LastBuildCells;
	Common.HostCellCount = LastHostCells;
	Common.WalkCapacity = WalkCapacity;
	Common.RecordCapacity = RecordCapacity;
	Common.WalkReadSlot = MATERIAL_CACHE_GLOBAL_GRID_COUNTER_WALK_END_FIRST;
	Common.WalkEndSlot = MATERIAL_CACHE_GLOBAL_GRID_COUNTER_WALK_END_FIRST;
	Common.NodeCapacity = NodeCapacity;
	Common.ContestCapacity = ContestCapacity;
	Common.LeafCapacity = LeafCapacity;
	Common.CountSlot = 0;
	Common.CountClamp = 0;
	Common.CountBias = 0;
	Common.TotalSlot = MATERIAL_CACHE_GLOBAL_GRID_NONE;
	Common.BaseInSlot = MATERIAL_CACHE_GLOBAL_GRID_NONE;
	Common.ArgSlot = 0;
	Common.ElementsPerGroup = MATERIAL_CACHE_GLOBAL_GRID_BUILD_THREADS;
	Common.CellSize = static_cast<float>(CellSize);
	Common.bContest = bContest ? 1u : 0u;
	Common.bFullRebuild = Batch.bFull ? 1u : 0u;

	return Graph;
}

void FMaterialCacheGlobalFieldGrid::AddWalkPasses(FRDGBuilder& GraphBuilder, const FBuildGraph& Graph)
{
	RDG_EVENT_SCOPE_STAT(GraphBuilder, MaterialCacheGlobalGridWalk, "Walk");

	const FMaterialCacheGlobalFieldGridBuildParameters& Common = Graph.Common;
	const FBuildPasses& Passes = Graph.Passes;
	const uint32 CellCount = LastBuildCells;

	TShaderMapRef<FMaterialCacheGlobalFieldGridBeginCS> BeginShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Begin"), BuildPassFlags(), BeginShader, AllocBuildParameters(GraphBuilder, Common, nullptr), FIntVector(1, 1, 1));

	if (LastHostCells > 0)
	{
		TShaderMapRef<FMaterialCacheGlobalFieldGridHostCellsCS> HostCellsShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("HostCells"), BuildPassFlags(), HostCellsShader, AllocBuildParameters(GraphBuilder, Common, nullptr), FIntVector(static_cast<int32>(GroupsOf(LastHostCells, MATERIAL_CACHE_GLOBAL_GRID_BUILD_THREADS)), 1, 1));
	}

	FMaterialCacheGlobalFieldGridWalkCS::FPermutationDomain WalkPermutation;
	WalkPermutation.Set<FMaterialCacheGlobalFieldGridWalkCS::FBoundaryTest>(bBoundaryTest);
	TShaderMapRef<FMaterialCacheGlobalFieldGridWalkCS> WalkShader(GetGlobalShaderMap(GMaxRHIShaderPlatform), WalkPermutation);

	// The walk, one depth per dispatch: the cells' slots directly, then each depth over the entries the one above listed
	for (uint32 Depth = 1; Depth <= Levels && CellCount > 0; Depth++)
	{
		// Depth d reads the entries between the list lengths after depths d-2 and d-1; the cells read none
		FMaterialCacheGlobalFieldGridBuildParameters* Parameters = AllocBuildParameters(GraphBuilder, Common, Depth == 1 ? nullptr : Passes.IndirectArgs);
		Parameters->Depth        = Depth;
		Parameters->WalkReadSlot = Depth >= 2 ? MATERIAL_CACHE_GLOBAL_GRID_COUNTER_WALK_END_FIRST + Depth - 2 : MATERIAL_CACHE_GLOBAL_GRID_NONE;
		Parameters->WalkEndSlot  = MATERIAL_CACHE_GLOBAL_GRID_COUNTER_WALK_END_FIRST + Depth - 1;

		if (Depth == 1)
		{
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Walk"), BuildPassFlags(), WalkShader, Parameters, WrappedGroups(CellCount));
		}
		else
		{
			AddArgsPass(GraphBuilder, Common, Passes, MATERIAL_CACHE_GLOBAL_GRID_COUNTER_WALK, Parameters->WalkReadSlot, Parameters->WalkEndSlot, WalkCapacity, 0, 1, MATERIAL_CACHE_GLOBAL_GRID_ARG_WALK);
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("Walk"), BuildPassFlags(), WalkShader, Parameters, Passes.IndirectArgs, MATERIAL_CACHE_GLOBAL_GRID_ARG_WALK * sizeof(FRHIDispatchIndirectParameters));
		}
	}
}

void FMaterialCacheGlobalFieldGrid::AddRecordsPass(FRDGBuilder& GraphBuilder, const FBuildGraph& Graph)
{
	RDG_EVENT_SCOPE_STAT(GraphBuilder, MaterialCacheGlobalGridRecords, "Records");

	const FMaterialCacheGlobalFieldGridBuildParameters& Common = Graph.Common;
	const FBuildPasses& Passes = Graph.Passes;
	const uint32 CellCount = LastBuildCells;

	if (CellCount == 0)
	{
		return;
	}

	// Every record, the cells' and the listed slots', so many per group
	AddArgsPass(GraphBuilder, Common, Passes, MATERIAL_CACHE_GLOBAL_GRID_COUNTER_WALK, MATERIAL_CACHE_GLOBAL_GRID_NONE, MATERIAL_CACHE_GLOBAL_GRID_COUNTER_WALK_END_FIRST + Levels, WalkCapacity, CellCount, MATERIAL_CACHE_GLOBAL_GRID_RECORDS_PER_GROUP, MATERIAL_CACHE_GLOBAL_GRID_ARG_RECORDS);
	FMaterialCacheGlobalFieldGridBuildRecordsCS::FPermutationDomain Permutation;
	Permutation.Set<FMaterialCacheGlobalFieldGridBuildRecordsCS::FFisherContest>(bFisherContest);
	Permutation.Set<FMaterialCacheGlobalFieldGridBuildRecordsCS::FShareWave>(static_cast<int32>(MaterialCacheGlobalGridShareWave()));

	TShaderMapRef<FMaterialCacheGlobalFieldGridBuildRecordsCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform), Permutation);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("BuildRecords"), BuildPassFlags(), Shader, AllocBuildParameters(GraphBuilder, Common, Passes.IndirectArgs), Passes.IndirectArgs, MATERIAL_CACHE_GLOBAL_GRID_ARG_RECORDS * sizeof(FRHIDispatchIndirectParameters));
}

void FMaterialCacheGlobalFieldGrid::AddStatsPass(FRDGBuilder& GraphBuilder, const FBuildGraph& Graph)
{
	if (CVarMaterialCacheGlobalGridStats.GetValueOnRenderThread() == 0)
	{
		return;
	}

	// The counters go on screen; the print data belongs to the frame's default view, which exists by the time the scene extensions run
	ShaderPrint::SetEnabled(true);
	ShaderPrint::RequestSpaceForCharacters(MATERIAL_CACHE_GLOBAL_GRID_STATS_CHARACTERS);
	ShaderPrint::RequestSpaceForTriangles(MATERIAL_CACHE_GLOBAL_GRID_STATS_TRIANGLES);

	if (!ShaderPrint::IsDefaultViewValid())
	{
		return;
	}

	TShaderMapRef<FMaterialCacheGlobalFieldGridPrintStatsCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	FMaterialCacheGlobalFieldGridPrintStatsParameters* Parameters = GraphBuilder.AllocParameters<FMaterialCacheGlobalFieldGridPrintStatsParameters>();
	ShaderPrint::SetParameters(GraphBuilder, Parameters->ShaderPrint);
	Parameters->Counters        = GraphBuilder.CreateSRV(Graph.Counters);
	Parameters->Levels          = Levels;
	Parameters->CellCount       = LastBuildCells;
	Parameters->HostCellCount   = LastHostCells;
	Parameters->PlacementCount  = LastPlacements;
	Parameters->InstanceCount   = static_cast<uint32>(Instances.Num());
	Parameters->CandidateCount  = LastCandidates;
	Parameters->WalkCapacity    = WalkCapacity;
	Parameters->NodeCapacity    = NodeCapacity;
	Parameters->ContestCapacity = ContestCapacity;
	Parameters->LeafCapacity    = LeafCapacity;

	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("PrintStats"), Shader, Parameters, FIntVector(1, 1, 1));
}

void FMaterialCacheGlobalFieldGrid::EnqueueCountersReadback(FRDGBuilder& GraphBuilder, const FBuildGraph& Graph)
{
	// One readback in flight; a build landing while one is pending simply reports through the next
	if (bReadbackPending)
	{
		return;
	}

	if (!CountersReadback.IsValid())
	{
		CountersReadback = MakeUnique<FRHIGPUBufferReadback>(TEXT("MaterialCache.GlobalFieldGrid.CountersReadback"));
	}

	AddEnqueueCopyPass(GraphBuilder, CountersReadback.Get(), Graph.Counters, MATERIAL_CACHE_GLOBAL_GRID_COUNTERS * sizeof(uint32));
	bReadbackPending = true;
}

void FMaterialCacheGlobalFieldGrid::PublishPoolViews(FRDGBuilder& GraphBuilder)
{
	GridSRV     = GridBuffer->GetOrCreateSRV(GraphBuilder.RHICmdList, FRHIBufferSRVCreateInfo());
	NodesSRV    = NodesBuffer->GetOrCreateSRV(GraphBuilder.RHICmdList, FRHIBufferSRVCreateInfo());
	ContestsSRV = ContestsBuffer->GetOrCreateSRV(GraphBuilder.RHICmdList, FRHIBufferSRVCreateInfo());
	LeavesSRV   = LeavesBuffer->GetOrCreateSRV(GraphBuilder.RHICmdList, FRHIBufferSRVCreateInfo());
}

void FMaterialCacheGlobalFieldGrid::Build(FRDGBuilder& GraphBuilder)
{
	const FBuildBatch Batch = BeginBuild();

	FBuildPlacements Placements = GatherPlacements(Batch);
	FBuildCells      Cells      = GatherCellCandidates(Batch, Placements.List);

	RebuildCount++;
	bLastBuildFull = Batch.bFull;

	// Nothing to do?
	if (!Batch.bFull && Batch.Cells.IsEmpty())
	{
		return;
	}

	RankCells(Batch, Placements.List, Cells);

	if (CVarMaterialCacheGlobalGridReport.GetValueOnRenderThread() != 0)
	{
		ReportInstances();
	}

	LastBuildCells = static_cast<uint32>(Cells.Coords.Num());
	LastHostCells  = static_cast<uint32>(Cells.HostCells.Num() / MATERIAL_CACHE_GLOBAL_GRID_HOST_CELL_UINT4S);
	LastPlacements = static_cast<uint32>(Placements.List.Num());
	LastCandidates = static_cast<uint32>(Cells.Candidates.Num());

	RDG_EVENT_SCOPE(GraphBuilder, "MaterialCache");
	RDG_EVENT_SCOPE(GraphBuilder, "GlobalGrid");

	// Build the passes
	const FBuildGraph Graph = CreateBuildGraph(GraphBuilder, Batch, Placements, Cells);
	AddWalkPasses(GraphBuilder, Graph);
	AddRecordsPass(GraphBuilder, Graph);
	AddStatsPass(GraphBuilder, Graph);
	EnqueueCountersReadback(GraphBuilder, Graph);

	bSyncPending = bAsyncBuild;
	PublishPoolViews(GraphBuilder);
}

void FMaterialCacheGlobalFieldGrid::PollReadback()
{
	if (!bReadbackPending || !CountersReadback.IsValid() || !CountersReadback->IsReady())
	{
		return;
	}

	// Read counters
	const uint32* Data = static_cast<const uint32*>(CountersReadback->Lock(MATERIAL_CACHE_GLOBAL_GRID_COUNTERS * sizeof(uint32)));
	BuiltNodes    = Data[MATERIAL_CACHE_GLOBAL_GRID_COUNTER_TAIL_NODES];
	BuiltContests = Data[MATERIAL_CACHE_GLOBAL_GRID_COUNTER_TAIL_CONTESTS];
	BuiltLeaves   = Data[MATERIAL_CACHE_GLOBAL_GRID_COUNTER_TAIL_LEAVES];
	BuiltWalk     = Data[MATERIAL_CACHE_GLOBAL_GRID_COUNTER_WALK];
	
	uint32     Overflow = Data[MATERIAL_CACHE_GLOBAL_GRID_COUNTER_OVERFLOW];
	const bool bWasFull = Data[MATERIAL_CACHE_GLOBAL_GRID_COUNTER_FULL] != 0;

	CountersReadback->Unlock();
	bReadbackPending = false;

	// Overflow bits persist until a full rebuild clears them, so once one is asked for the rest are the same news
	if (bWasFull)
	{
		bAwaitingFull = false;
	}

	if (bWasFull && Overflow == 0)
	{
		const double       Now = FPlatformTime::Seconds();
		const FUintVector4 Tails(BuiltNodes, BuiltContests, BuiltLeaves, BuiltWalk);

		if (!bHavePeak)
		{
			PeakFullTails = Tails;
			PeakSince     = Now;
			bHavePeak     = true;
		}
		else
		{
			PeakFullTails = FUintVector4(
				FMath::Max(PeakFullTails.X, Tails.X),
				FMath::Max(PeakFullTails.Y, Tails.Y),
				FMath::Max(PeakFullTails.Z, Tails.Z),
				FMath::Max(PeakFullTails.W, Tails.W));
		}
	}

	if (Overflow == 0 || bAwaitingFull)
	{
		return;
	}
	
	const uint32 MaxNodes = static_cast<uint32>(FMath::Max(0, CVarMaterialCacheGlobalGridMaxNodes.GetValueOnRenderThread()));
	const uint32 PoolOverflow = MATERIAL_CACHE_GLOBAL_GRID_OVERFLOW_NODES | MATERIAL_CACHE_GLOBAL_GRID_OVERFLOW_CONTESTS | MATERIAL_CACHE_GLOBAL_GRID_OVERFLOW_LEAVES;

	bAwaitingFull = true;

	if (!bWasFull && (Overflow & PoolOverflow) != 0 && (Overflow & ~PoolOverflow) == 0)
	{
		bCompacting = true;
		MarkAllDirty();
		return;
	}

	if (Overflow & MATERIAL_CACHE_GLOBAL_GRID_OVERFLOW_WALK)
	{
		const uint32 Grown = GrownCapacity(BuiltWalk);
		UE_LOGF(LogRenderer, Display, "Material cache global field grid: the walk listed %u slots and the list held %u; growing to %u and rebuilding", BuiltWalk, WalkCapacity, Grown);
		WalkCapacity = Grown;
	}

	if (Overflow & MATERIAL_CACHE_GLOBAL_GRID_OVERFLOW_NODES)
	{
		const uint32 Wanted = GrownCapacity(BuiltNodes);
		const uint32 Grown  = MaxNodes > 0 ? FMath::Min(Wanted, MaxNodes) : Wanted;

		if (Grown > NodeCapacity)
		{
			UE_LOGF(LogRenderer, Display, "Material cache global field grid: the build wanted %u nodes and the pool held %u; growing to %u and rebuilding", BuiltNodes, NodeCapacity, Grown);
			NodeCapacity = Grown;
		}
		else
		{
			UE_LOGF(LogRenderer, Error, "Material cache global field grid: the build wanted %u nodes, over the %u node budget; the cells that did not fit keep their leading field", BuiltNodes, NodeCapacity);
		}
	}

	if (Overflow & MATERIAL_CACHE_GLOBAL_GRID_OVERFLOW_CONTESTS)
	{
		const uint32 Grown = GrownCapacity(BuiltContests);
		UE_LOGF(LogRenderer, Display, "Material cache global field grid: the build wanted %u contest records and the pool held %u; growing to %u and rebuilding", BuiltContests, ContestCapacity, Grown);
		ContestCapacity = Grown;
	}

	if (Overflow & MATERIAL_CACHE_GLOBAL_GRID_OVERFLOW_LEAVES)
	{
		const uint32 Grown = GrownCapacity(BuiltLeaves);
		UE_LOGF(LogRenderer, Display, "Material cache global field grid: the build wanted %u leaves and the pool held %u; growing to %u and rebuilding", BuiltLeaves, LeafCapacity, Grown);
		LeafCapacity = Grown;
	}

	MarkAllDirty();
}

FMaterialCacheGlobalFieldGridBindingData FMaterialCacheGlobalFieldGrid::GetBindingData() const
{
	FMaterialCacheGlobalFieldGridBindingData Out;

	if (!GridSRV || Resolution == 0)
	{
		return Out;
	}

	const FDFVector3 DFOrigin(Origin);

	Out.GridSRV          = GridSRV;
	Out.NodesSRV         = NodesSRV;
	Out.ContestsSRV      = ContestsSRV;
	Out.LeavesSRV        = LeavesSRV;
	Out.OriginHigh       = DFOrigin.High;
	Out.OriginLow        = DFOrigin.Low;
	Out.InvCellSize      = static_cast<float>(1.0 / CellSize);
	Out.Resolution       = Resolution;
	Out.SlotsPerCellLog2 = SlotsPerCellLog2;

	return Out;
}

void FMaterialCacheGlobalFieldGrid::UpdateStats()
{
#if STATS
	FieldsHostStat.Set(Instances.GetAllocatedSize());
	CellsHostStat.Set(CellStates.GetAllocatedSize() + DirtyCells.GetAllocatedSize());
	UploadHostStat.Set(UploadBytes);

	GridBufferStat.Set(GridBuffer.IsValid() ? GridBuffer->GetSize() : 0);
	NodesBufferStat.Set(NodesBuffer.IsValid() ? NodesBuffer->GetSize() : 0);
	ContestsBufferStat.Set(ContestsBuffer.IsValid() ? ContestsBuffer->GetSize() : 0);
	LeavesBufferStat.Set(LeavesBuffer.IsValid() ? LeavesBuffer->GetSize() : 0);

	SET_DWORD_STAT(STAT_MaterialCacheGlobalGridFields, Instances.Num());
	SET_DWORD_STAT(STAT_MaterialCacheGlobalGridPlacements, LastPlacements);
	SET_DWORD_STAT(STAT_MaterialCacheGlobalGridBlockCount, CellStates.Num());
	SET_DWORD_STAT(STAT_MaterialCacheGlobalGridBuiltCells, LastBuildCells);
	SET_DWORD_STAT(STAT_MaterialCacheGlobalGridCovered, LastHostCells);
	SET_DWORD_STAT(STAT_MaterialCacheGlobalGridRecords, LastBuildCells + BuiltWalk);
	SET_DWORD_STAT(STAT_MaterialCacheGlobalGridNodes, BuiltNodes);
	SET_DWORD_STAT(STAT_MaterialCacheGlobalGridContests, BuiltContests);
	SET_DWORD_STAT(STAT_MaterialCacheGlobalGridLeaves, BuiltLeaves);
	SET_DWORD_STAT(STAT_MaterialCacheGlobalGridRebuilds, RebuildCount);
#endif // STATS
}
