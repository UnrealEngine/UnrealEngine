// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MaterialCacheGlobalFieldGridShaders.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/SparseArray.h"
#include "MaterialCache/MaterialCacheStats.h"
#include "Math/Box.h"
#include "Math/IntVector.h"
#include "MaterialCacheDefinitions.h"
#include "Math/Vector.h"
#include "Misc/Guid.h"
#include "RHIResources.h"
#include "RenderGraphDefinitions.h"
#include "Templates/RefCounting.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

class FRDGBuffer;
class FRDGBufferUAV;
class FRDGBuilder;
class FRDGPooledBuffer;
class FRHIGPUBufferReadback;
class FRHIShaderResourceView;
class UWorld;
struct FMaterialCacheFieldData;
class FMaterialCacheGlobalFieldGridBuildParameters;

struct FMaterialCacheGlobalFieldGridBindingData
{
	FRHIShaderResourceView* GridSRV = nullptr;
	FRHIShaderResourceView* NodesSRV = nullptr;
	FRHIShaderResourceView* ContestsSRV = nullptr;

	/** View of the direct leaf pool */
	FRHIShaderResourceView* LeavesSRV = nullptr;

	FVector3f OriginHigh = FVector3f::ZeroVector;
	FVector3f OriginLow = FVector3f::ZeroVector;
	float InvCellSize = 0.0f;
	uint32 Resolution = 0;

	/** Log2 of slots per cell per axis */
	uint32 SlotsPerCellLog2 = 0;
};

struct FBuildBatch;
struct FBuildPlacements;
struct FBuildCells;
struct FBuildGraph;

class FMaterialCacheGlobalFieldGrid
{
public:
	FMaterialCacheGlobalFieldGrid();
	~FMaterialCacheGlobalFieldGrid();

	void Register(const TSharedPtr<const FMaterialCacheFieldData>& Field);
	void Unregister(const TSharedPtr<const FMaterialCacheFieldData>& Field);
	void SetViewOrigin(const FVector& ViewOrigin);
	void SyncResidency();
	void Update(FRDGBuilder& GraphBuilder);
	void SyncBeforeConsumers(FRDGBuilder& GraphBuilder);
	FMaterialCacheGlobalFieldGridBindingData GetBindingData() const;

private:
	struct FInstance
	{
		TSharedPtr<const FMaterialCacheFieldData> Field;
		FBox Bounds = FBox(ForceInit);
		uint32 PeerGroup = 0;
		uint16 Tag = 0;
		bool bAligned = false;

		/** Log2 of grid slots per field cell when aligned */
		uint8 AlignedShift = 0;

		/** Placed in the provider as of the last residency sync */
		bool bResident = false;
	};

	struct FPlacementKey
	{
		bool operator==(const FPlacementKey& Other) const
		{
			return Guid == Other.Guid && Translation == Other.Translation && Rotation == Other.Rotation
				&& Scale == Other.Scale && PeerGroup == Other.PeerGroup && Tag == Other.Tag;
		}

		friend uint32 GetTypeHash(const FPlacementKey& Key)
		{
			return HashCombine(HashCombine(HashCombine(GetTypeHash(Key.Guid), GetTypeHash(Key.Translation)),
				HashCombine(GetTypeHash(Key.Rotation), GetTypeHash(Key.Scale))), HashCombine(Key.PeerGroup, Key.Tag));
		}

		FGuid Guid;

		FIntVector Translation = FIntVector::ZeroValue;
		FIntVector4 Rotation = FIntVector4(0, 0, 0, 0);
		FIntVector Scale = FIntVector::ZeroValue;
		uint32 PeerGroup = 0;
		uint16 Tag = 0;
	};

	struct FPlacement
	{
		const FInstance* Instance = nullptr;
	};
	
	struct FMaterialCacheGlobalFieldGridCandidate
	{
		bool operator<(const FMaterialCacheGlobalFieldGridCandidate& Other) const
		{
			if (Coverage != Other.Coverage)
			{
				return Coverage > Other.Coverage;
			}

			if (Tag != Other.Tag)
			{
				return Tag < Other.Tag;
			}

			return Placement < Other.Placement;
		}

		uint32 Placement = 0;
		double Coverage = 0.0;
		uint16 Tag = 0;
	};

	struct FBuildBatch
	{
		TSet<FIntVector> Cells;
		bool bFull = false;
	};

	struct FBuildPlacements
	{
		TArray<FPlacement> List;
		TArray<UE::HLSL::FMaterialCacheGlobalGridInstanceClaim> Claims;
		TArray<UE::HLSL::FMaterialCacheGlobalGridInstanceIdentity> Identities;
		TArray<UE::HLSL::FMaterialCacheGlobalGridInstancePlacement> Rows;
	};

	struct FBuildCells
	{
		TMap<FIntVector, TArray<FMaterialCacheGlobalFieldGridCandidate>> Lists;
		TArray<FIntVector4> Coords;
		TArray<FUintVector2> Ranges;
		TArray<uint32> Candidates;

		/** Cell index then entry, per cell the host decides */
		TArray<FUintVector4> HostCells;
	};

	struct FBuildPasses
	{
		FRDGBuffer* IndirectArgs = nullptr;
		FRDGBufferUAV* IndirectArgsUAV = nullptr;
	};

	struct FBuildGraph
	{
		FMaterialCacheGlobalFieldGridBuildParameters Common;
		FBuildPasses Passes;
		FRDGBufferRef Counters = nullptr;
	};

	struct FCellState
	{
		int32 Candidates = 0;
		uint16 LeadTag = 0;
	};

	bool ChoosePhase();

	static FIntVector QuantizePhase(const FVector& InPhase);

	FVector GetPhaseOf(const FBox& Bounds) const;

	bool GetCellRange(const FBox& Bounds, FIntVector& OutMin, FIntVector& OutMax) const;

	FBox LatticeCellBox(const FIntVector& Cell) const;

	void PrepareInstance(FInstance& Instance) const;

	bool MakeWideEntry(const FInstance& Instance, const FIntVector& Cell, FUintVector4& OutEntry) const;

	void AddHostCell(FBuildCells& Cells, const FIntVector& Cell, const FUintVector4& Entry) const;

	void ReportInstances() const;

	void MarkDirty(const FBox& Bounds);

	void MarkAllDirty();

	bool EnsurePools();

	void ReleasePools();

	static uint32 GrownCapacity(uint32 Demand);

	void ShrinkPoolsToDemand(const FUintVector4& Demand);

	void Build(FRDGBuilder& GraphBuilder);

	FBuildBatch BeginBuild();

	bool BatchTouches(const FBuildBatch& Batch, const FIntVector& CellMin, const FIntVector& CellMax) const;

	static FPlacementKey MakePlacementKey(const FInstance& Instance);

	FBuildPlacements GatherPlacements(const FBuildBatch& Batch) const;

	FBuildCells GatherCellCandidates(const FBuildBatch& Batch, const TArray<FPlacement>& Placements) const;

	void RankCells(const FBuildBatch& Batch, const TArray<FPlacement>& Placements, FBuildCells& Cells);

	FBuildGraph CreateBuildGraph(FRDGBuilder& GraphBuilder, const FBuildBatch& Batch, FBuildPlacements& Placements, FBuildCells& Cells);

	void AddWalkPasses(FRDGBuilder& GraphBuilder, const FBuildGraph& Graph);

	void AddRecordsPass(FRDGBuilder& GraphBuilder, const FBuildGraph& Graph);

	void AddStatsPass(FRDGBuilder& GraphBuilder, const FBuildGraph& Graph);

	void EnqueueCountersReadback(FRDGBuilder& GraphBuilder, const FBuildGraph& Graph);

	void PublishPoolViews(FRDGBuilder& GraphBuilder);

	ERDGPassFlags BuildPassFlags() const;

	void AddArgsPass(FRDGBuilder& GraphBuilder, const FMaterialCacheGlobalFieldGridBuildParameters& Common, const FBuildPasses& Passes, uint32 CountSlot, uint32 BaseInSlot, uint32 TotalSlot, uint32 CountClamp, uint32 CountBias, uint32 ElementsPerGroup, uint32 ArgSlot);

	void PollReadback();

	void UpdateStats();

	bool ApplySettings();

	/** Registered placements */
	TSparseArray<FInstance> Instances;

	/** Each field's index into Instances, so a second Register of the same field is nothing */
	TMap<FGuid, int32> Registered;

	/** Provider residency generation the instances were last synced to */
	uint32 SeenResidencyGeneration = 0;

	/** Lattice cells some placement reaches, as of their last build */
	TMap<FIntVector, FCellState> CellStates;

	/** Lattice cells whose next build must redo them */
	TSet<FIntVector> DirtyCells;

	/** The next build redoes every cell from empty pools */
	bool bFullRebuild = true;

	/** A full rebuild was asked for over an overflow; its readback clears the overflow bits that asked */
	bool bAwaitingFull = false;

	/** The pending full rebuild compacts pools an incremental build filled, which is logged when it runs */
	bool bCompacting = false;

	/** Whether this build's passes run on async compute, following the cvar */
	bool bAsyncBuild = false;

	/** An async build ran this frame and its pools still owe the graphics pipe a join */
	bool bSyncPending = false;

	/** Min corner of the covered box, always Phase plus a multiple of CellSize */
	FVector Origin = FVector::ZeroVector;

	/** Lattice cell at the box's min corner */
	FIntVector OriginCell = FIntVector::ZeroValue;

	/** Offset of the cell lattice within one cell */
	FVector Phase = FVector::ZeroVector;

	/** The lattice currently in force */
	FIntVector PhaseKey = FIntVector::ZeroValue;

	bool bPhaseAdopted = false;

	/** Whether Origin holds a real placement, so a forced re-place cannot be mistaken for a no-op */
	bool bOriginPlaced = false;

	double CellSize = 0.0;

	/** World size of one slot on the grid's lattice */
	double SlotSize = 0.0;

	double VoxelSize = 0.0;

	uint32 Resolution = 0;

	/** Log2 of slots per cell per axis */
	uint32 SlotsPerCellLog2 = 0;

	/** Tree depth below a cell */
	uint32 Levels = 0;

	/** Where the view last was, before snapping */
	FVector ViewOrigin = FVector::ZeroVector;

	bool bContest = true;
	bool bFisherContest = true;
	bool bBoundaryTest = false;

	/** Single owner root cells carry the owner's cell scale, offset and slot base */
	bool bWideEntries = true;

	/** Direct leaves of fields coarser than the slot start at the deepest node holding the slot */
	bool bStartNodes = true;

	uint32 BuiltNodes = 0;

	uint32 BuiltContests = 0;

	uint32 BuiltLeaves = 0;

	uint32 BuiltWalk = 0;

	uint32 WalkCapacity = 0;

	uint32 NodeCapacity = 0;

	uint32 ContestCapacity = 0;

	/** Direct leaves the pool holds */
	uint32 LeafCapacity = 0;

	uint32 LastBuildCells = 0;

	uint32 LastHostCells = 0;

	uint32 LastPlacements = 0;

	uint32 LastCandidates = 0;

	bool bLastBuildFull = false;

	uint32 RebuildCount = 0;

	uint64 UploadBytes = 0;

	TRefCountPtr<FRDGPooledBuffer> GridBuffer;

	TRefCountPtr<FRDGPooledBuffer> NodesBuffer;

	TRefCountPtr<FRDGPooledBuffer> ContestsBuffer;

	/** Direct leaf pool */
	TRefCountPtr<FRDGPooledBuffer> LeavesBuffer;

	TRefCountPtr<FRDGPooledBuffer> CountersBuffer;

	FRHIShaderResourceView* GridSRV = nullptr;

	FRHIShaderResourceView* NodesSRV = nullptr;

	FRHIShaderResourceView* ContestsSRV = nullptr;

	/** View of the direct leaf pool */
	FRHIShaderResourceView* LeavesSRV = nullptr;

	/** The counters of the build in flight, one at a time */
	TUniquePtr<FRHIGPUBufferReadback> CountersReadback;

	bool bReadbackPending = false;

	/** Highest tails any complete full rebuild reported since PeakSince: nodes, contests, leaves and walk */
	FUintVector4 PeakFullTails = FUintVector4(0, 0, 0, 0);

	/** When the current trim window opened, in platform seconds */
	double PeakSince = 0.0;

	bool bHavePeak = false;

	FMaterialCacheMemoryStat FieldsHostStat;
	FMaterialCacheMemoryStat CellsHostStat;
	FMaterialCacheMemoryStat UploadHostStat;
	FMaterialCacheMemoryStat GridBufferStat;
	FMaterialCacheMemoryStat NodesBufferStat;
	FMaterialCacheMemoryStat ContestsBufferStat;
	FMaterialCacheMemoryStat LeavesBufferStat;
};
