// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialCache/MaterialCacheFieldProvider.h"
#include "MaterialCache/MaterialCacheStats.h"
#include "LogRenderer.h"
#include "Containers/ArrayView.h"
#include "HAL/IConsoleManager.h"
#include "Math/DoubleFloat.h"
#include "Math/QuatRotationTranslationMatrix.h"
#include "Math/UnitConversion.h"
#include "Misc/OutputDevice.h"
#include "RHI.h"
#include "RHICommandList.h"
#include "RHITransition.h"
#include "RenderGraphBuilder.h"
#include "Stats/Stats.h"

static FMaterialCacheFieldProvider* GMaterialCacheFieldProvider = nullptr;

static constexpr int32 GMaterialCacheFieldAtlasGrowthNumerator = 3;
static constexpr int32 GMaterialCacheFieldAtlasGrowthDenominator = 2;
static constexpr int32 GMaterialCacheFieldAtlasMaxDepthRatio = 4;
static constexpr int32 GMaterialCacheFieldPoolGrowthNumerator = 3;
static constexpr int32 GMaterialCacheFieldPoolGrowthDenominator = 2;
static constexpr uint32 GMaterialCacheFieldEntryBufferMinElements = 512u;
static constexpr float GMaterialCacheFieldEntryBufferGrowth = 1.5f;

DECLARE_MEMORY_STAT(TEXT("Field snapshots"), STAT_MaterialCacheCpu_FieldSnapshots, STATGROUP_MaterialCacheCPU);
DECLARE_MEMORY_STAT(TEXT("Field loads in flight"), STAT_MaterialCacheCpu_FieldLoads, STATGROUP_MaterialCacheCPU);
DECLARE_MEMORY_STAT(TEXT("Field pools"), STAT_MaterialCacheCpu_FieldPools, STATGROUP_MaterialCacheCPU);

DECLARE_MEMORY_STAT_POOL(TEXT("Field atlas, resident fields"), STAT_MaterialCacheGpu_FieldAtlasResident, STATGROUP_MaterialCacheGPU, FPlatformMemory::MCR_GPU);
DECLARE_MEMORY_STAT_POOL(TEXT("Field atlas, unused"), STAT_MaterialCacheGpu_FieldAtlasUnused, STATGROUP_MaterialCacheGPU, FPlatformMemory::MCR_GPU);
DECLARE_MEMORY_STAT_POOL(TEXT("Field brick table, unused"), STAT_MaterialCacheGpu_FieldBrickTableUnused, STATGROUP_MaterialCacheGPU, FPlatformMemory::MCR_GPU);
DECLARE_MEMORY_STAT_POOL(TEXT("Field entries"), STAT_MaterialCacheGpu_FieldEntries, STATGROUP_MaterialCacheGPU, FPlatformMemory::MCR_GPU);

DECLARE_CYCLE_STAT(TEXT("Field update"), STAT_MaterialCache_FieldUpdate, STATGROUP_MaterialCacheCPU);

static TAutoConsoleVariable<int32> CVarMaterialCacheFieldAtlasInitialSize(
	TEXT("r.MaterialCache.FieldAtlasInitialSize"),
	64,
	TEXT("Smallest edge in texels the shared material cache volumetric field atlas is allocated at"),
	ECVF_RenderThreadSafe | ECVF_ReadOnly
);

static TAutoConsoleVariable<int32> CVarMaterialCacheFieldAtlasMaxSize(
	TEXT("r.MaterialCache.FieldAtlasMaxSize"),
	1024,
	TEXT("Ceiling in texels per axis on how far the shared material cache volumetric field atlas grows"),
	ECVF_RenderThreadSafe
);

static void ReportMaterialCacheFields(FOutputDevice& Ar)
{
	if (!GMaterialCacheFieldProvider)
	{
		Ar.Logf(TEXT("Material cache field provider is not initialized"));
		return;
	}

	GMaterialCacheFieldProvider->Report(Ar);
}

static FAutoConsoleCommandWithOutputDevice CCmdMaterialCacheFieldReport(
	TEXT("r.MaterialCache.Field.Report"),
	TEXT("Print every registered field with its atlas memory"),
	FConsoleCommandWithOutputDeviceDelegate::CreateStatic(&ReportMaterialCacheFields)
);

// TODO: To compress or not
static constexpr EPixelFormat GMaterialCacheFieldAtlasFormat = PF_G16R16;

static UE::HLSL::FMaterialCacheFieldEntry PackFieldEntry(const FMaterialCacheFieldDesc& Desc, const FTransform& LocalToWorld, const FMaterialCacheFieldProvider::FTableOffsets& Tables, uint32 TagOffset)
{
	checkf(Desc.BrickGrid.GetMax() < MATERIAL_CACHE_FIELD_MAX_AXIS, TEXT("Field brick grid exceeds the packed header"));

	const bool bAxisAligned = LocalToWorld.GetRotation().IsIdentity(UE_KINDA_SMALL_NUMBER);

	const FVector WorldOffset = LocalToWorld.TransformPosition(FVector(Desc.Offset));
	const FVector WorldInvExtent = FVector(Desc.InvExtent) / LocalToWorld.GetScale3D();

	const FDFVector3 DFWorldOffset(WorldOffset);

	UE::HLSL::FMaterialCacheFieldEntry Out;
	Out.OffsetHigh = FUintVector3(
		FMath::AsUInt(DFWorldOffset.High.X),
		FMath::AsUInt(DFWorldOffset.High.Y),
		FMath::AsUInt(DFWorldOffset.High.Z)
	);

	Out.OffsetLow = FUintVector3(
		FMath::AsUInt(DFWorldOffset.Low.X),
		FMath::AsUInt(DFWorldOffset.Low.Y),
		FMath::AsUInt(DFWorldOffset.Low.Z)
	);

	Out.InvExtentTimesBrickGrid = FUintVector3(
		FMath::AsUInt(static_cast<float>(WorldInvExtent.X * Desc.BrickGrid.X)),
		FMath::AsUInt(static_cast<float>(WorldInvExtent.Y * Desc.BrickGrid.Y)),
		FMath::AsUInt(static_cast<float>(WorldInvExtent.Z * Desc.BrickGrid.Z))
	);

	Out.PackedFlags = MATERIAL_CACHE_FIELD_FLAG_VALID
		| ((static_cast<uint32>(Desc.PayloadKind) & 0x7) << 8)
		| (bAxisAligned ? 0u : MATERIAL_CACHE_FIELD_FLAG_PLACEMENT);

	Out.PackedBrickGrid = (static_cast<uint32>(Desc.BrickGrid.X) & MATERIAL_CACHE_FIELD_BRICK_SLOT_MASK)
		| ((static_cast<uint32>(Desc.BrickGrid.Y) & MATERIAL_CACHE_FIELD_BRICK_SLOT_MASK) << MATERIAL_CACHE_FIELD_BRICK_SLOT_BITS)
		| ((static_cast<uint32>(Desc.BrickGrid.Z) & MATERIAL_CACHE_FIELD_BRICK_SLOT_MASK) << (2 * MATERIAL_CACHE_FIELD_BRICK_SLOT_BITS));

	Out.Pad4               = 0;
	Out.Pad3               = 0;
	Out.TagOffset          = TagOffset;
	Out.BrickTableOffset   = Tables.Slots;
	Out.BrickBlocksOffset  = Tables.Blocks;
	Out.BrickMomentsOffset = Tables.Moments;

	Out.PlacementRow0 = FUintVector3::ZeroValue;
	Out.PlacementRow1 = FUintVector3::ZeroValue;
	Out.PlacementRow2 = FUintVector3::ZeroValue;
	Out.Pad0 = 0;
	Out.Pad1 = 0;
	Out.Pad2 = FUintVector4::ZeroValue;

	if (!bAxisAligned)
	{
		const FMatrix Rotation = FQuatRotationMatrix(LocalToWorld.GetRotation());

		const FVector Diagonal(
			WorldInvExtent.X * Desc.BrickGrid.X,
			WorldInvExtent.Y * Desc.BrickGrid.Y,
			WorldInvExtent.Z * Desc.BrickGrid.Z
		);

		FUintVector3* Rows[3] = { &Out.PlacementRow0, &Out.PlacementRow1, &Out.PlacementRow2 };
		const EAxis::Type Axes[3] = { EAxis::X, EAxis::Y, EAxis::Z };

		for (int32 i = 0; i < 3; i++)
		{
			const FVector Row = Rotation.GetScaledAxis(Axes[i]) * Diagonal[i];

			*Rows[i] = FUintVector3(
				FMath::AsUInt(static_cast<float>(Row.X)),
				FMath::AsUInt(static_cast<float>(Row.Y)),
				FMath::AsUInt(static_cast<float>(Row.Z))
			);
		}
	}

	return Out;
}

static uint32 GetAtlasTexelBytes()
{
	return GPixelFormats[GMaterialCacheFieldAtlasFormat].BlockBytes;
}

static int32 AlignUp(int32 Value, int32 Alignment)
{
	return FMath::DivideAndRoundUp(Value, Alignment) * Alignment;
}

static int32 GetAtlasMaxAxis()
{
	return FMath::Clamp(
		CVarMaterialCacheFieldAtlasMaxSize.GetValueOnAnyThread(),
		MATERIAL_CACHE_FIELD_ATLAS_GROW_ALIGNMENT_XY,
		MATERIAL_CACHE_FIELD_MAX_AXIS
	);
}

static int32 GetBrickStride(uint32 Meta)
{
	const int32 N = 1 << (Meta & MATERIAL_CACHE_FIELD_BRICK_LOG2N_MASK);
	return (Meta & MATERIAL_CACHE_FIELD_BRICK_UNSHARED) ? 2 * N : N + 1;
}

static uint32 PackPageCell(int32 X, int32 Y)
{
	return static_cast<uint32>(X) | (static_cast<uint32>(Y) << MATERIAL_CACHE_FIELD_PAGE_CELL_SHIFT);
}

static FIntPoint UnpackPageCell(uint32 Cell)
{
	return FIntPoint(Cell & MATERIAL_CACHE_FIELD_PAGE_CELL_MASK, Cell >> MATERIAL_CACHE_FIELD_PAGE_CELL_SHIFT);
}

static void UploadBrickRun(FRHICommandListImmediate& RHICmdList, FRHITexture* Atlas, const FIntVector& Box, const uint8* Payload, const FIntVector& Source, const FIntVector& Dest, int32 Stride, int32 Count)
{
	if (Count <= 0)
	{
		return;
	}

	const uint32 TexelBytes = GetAtlasTexelBytes();
	const int64 SourceTexel = (static_cast<int64>(Source.Z) * Box.Y + Source.Y) * Box.X + Source.X;

	const FUpdateTextureRegion3D Region(
		Dest.X, Dest.Y, Dest.Z,
		0, 0, 0,
		Stride * Count, Stride, Stride
	);

	RHICmdList.UpdateTexture3D(
		Atlas,
		0,
		Region,
		Box.X * TexelBytes,
		Box.X * Box.Y * TexelBytes,
		Payload + SourceTexel * TexelBytes
	);
}

static FString FormatMemory(uint64 Bytes)
{
	const FNumericUnit<double> Quantized = FUnitConversion::QuantizeUnitsToBestFit(static_cast<double>(Bytes), EUnit::Bytes);
	return FString::Printf(TEXT("%.2f %s"), Quantized.Value, FUnitConversion::GetUnitDisplayString(Quantized.Units));
}

const TCHAR* FMaterialCacheFieldProvider::GetStateName(EResidencyState State, bool bEvictable)
{
	switch (State)
	{
	case EResidencyState::Pending:
		return TEXT("pending");
	case EResidencyState::Loading:
		return TEXT("loading");
	case EResidencyState::Resident:
		return bEvictable ? TEXT("resident, evictable") : TEXT("resident");
	default:
		return TEXT("FAILED");
	}
}

FMaterialCacheFieldProvider::FMaterialCacheFieldProvider()
	: AtlasUnusedStat(GET_STATFNAME(STAT_MaterialCacheGpu_FieldAtlasUnused), EMaterialCacheMemoryKind::Gpu)
	, AtlasResidentStat(GET_STATFNAME(STAT_MaterialCacheGpu_FieldAtlasResident), EMaterialCacheMemoryKind::Gpu)
	, BrickTableUnusedStat(GET_STATFNAME(STAT_MaterialCacheGpu_FieldBrickTableUnused), EMaterialCacheMemoryKind::Gpu)
	, EntryBufferStat(GET_STATFNAME(STAT_MaterialCacheGpu_FieldEntries), EMaterialCacheMemoryKind::Gpu)
	, SnapshotStat(GET_STATFNAME(STAT_MaterialCacheCpu_FieldSnapshots), EMaterialCacheMemoryKind::Cpu)
	, LoadStat(GET_STATFNAME(STAT_MaterialCacheCpu_FieldLoads), EMaterialCacheMemoryKind::Cpu)
	, PoolStat(GET_STATFNAME(STAT_MaterialCacheCpu_FieldPools), EMaterialCacheMemoryKind::Cpu)
{
}

void FMaterialCacheFieldProvider::Initialize()
{
	if (!GMaterialCacheFieldProvider)
	{
		GMaterialCacheFieldProvider = new FMaterialCacheFieldProvider();
	}
}

void FMaterialCacheFieldProvider::Shutdown()
{
	if (GMaterialCacheFieldProvider)
	{
		delete GMaterialCacheFieldProvider;
		GMaterialCacheFieldProvider = nullptr;
	}
}

FMaterialCacheFieldProvider& FMaterialCacheFieldProvider::Get()
{
	check(GMaterialCacheFieldProvider);

	return *GMaterialCacheFieldProvider;
}

bool FMaterialCacheFieldProvider::AllocateRange(TArray<FFreeRange>& Ranges, int32 Count, uint32& OutOffset)
{
	int32 Best = INDEX_NONE;

	for (int32 i = 0; i < Ranges.Num(); ++i)
	{
		if (Ranges[i].Count >= Count && (Best == INDEX_NONE || Ranges[i].Count < Ranges[Best].Count))
		{
			Best = i;
		}
	}

	if (Best == INDEX_NONE)
	{
		return false;
	}

	OutOffset = Ranges[Best].Offset;
	Ranges[Best].Offset += Count;
	Ranges[Best].Count  -= Count;

	if (Ranges[Best].Count == 0)
	{
		Ranges.RemoveAt(Best);
	}

	return true;
}

void FMaterialCacheFieldProvider::FreeRange(TArray<FFreeRange>& Ranges, uint32 Offset, int32 Count)
{
	if (Count <= 0)
	{
		return;
	}

	int32 Index = 0;
	while (Index < Ranges.Num() && Ranges[Index].Offset < Offset)
	{
		Index++;
	}

	Ranges.Insert(FFreeRange { Offset, Count }, Index);

	if (Index + 1 < Ranges.Num() && Ranges[Index].Offset + Ranges[Index].Count == Ranges[Index + 1].Offset)
	{
		Ranges[Index].Count += Ranges[Index + 1].Count;
		Ranges.RemoveAt(Index + 1);
	}

	if (Index > 0 && Ranges[Index - 1].Offset + Ranges[Index - 1].Count == Ranges[Index].Offset)
	{
		Ranges[Index - 1].Count += Ranges[Index].Count;
		Ranges.RemoveAt(Index);
	}
}

bool FMaterialCacheFieldProvider::AllocatePoolRange(FPool& Pool, int32 Count, uint32& OutOffset)
{
	if (Count <= 0)
	{
		OutOffset = 0;
		return true;
	}

	if (AllocateRange(Pool.FreeRanges, Count, OutOffset))
	{
		return true;
	}

	OutOffset  = static_cast<uint32>(Pool.Size);
	Pool.Size += Count;

	return true;
}

void FMaterialCacheFieldProvider::FreePoolRange(FPool& Pool, uint32 Offset, int32 Count)
{
	FreeRange(Pool.FreeRanges, Offset, Count);
}

template <typename ElementType>
void FMaterialCacheFieldProvider::GrowPoolBuffer(FRHICommandListImmediate& RHICmdList, FPool& Pool, const TCHAR* Name)
{
	const uint64 MinBufferSize = sizeof(ElementType) * static_cast<uint64>(Pool.Size);

	if (Pool.Size <= 0 || (Pool.Buffer.IsValid() && Pool.Buffer->GetDesc().Size >= MinBufferSize))
	{
		return;
	}

	const int32 ElementCount = FMath::Max(Pool.Size, Pool.Size / GMaterialCacheFieldPoolGrowthDenominator * GMaterialCacheFieldPoolGrowthNumerator);

	FBufferRHIRef Grown = RHICmdList.CreateBuffer(
		FRHIBufferCreateDesc::CreateStructured<ElementType>(Name, static_cast<uint32>(ElementCount))
			.AddUsage(EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::ShaderResource)
			.DetermineInitialState()
	);

	// Placed fields stay where they are, so the old contents carry over
	if (Pool.Buffer.IsValid())
	{
		RHICmdList.CopyBufferRegion(Grown, 0, Pool.Buffer, 0, Pool.Buffer->GetDesc().Size);
	}

	Pool.Buffer    = Grown;
	Pool.BufferSRV = RHICmdList.CreateShaderResourceView(
		Pool.Buffer,
		FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(Pool.Buffer)
	);
}

template <typename ElementType>
void FMaterialCacheFieldProvider::UploadPoolRange(FRHICommandListImmediate& RHICmdList, const FPool& Pool, uint32 Offset, TConstArrayView<ElementType> Elements, const TCHAR* Name)
{
	if (!Pool.Buffer.IsValid() || Elements.IsEmpty())
	{
		return;
	}

	const FRHIBufferCreateDesc StagingDesc =
		FRHIBufferCreateDesc::CreateStructured<ElementType>(Name, Elements.Num())
			.AddUsage(EBufferUsageFlags::Static)
			.SetInitialState(ERHIAccess::CopySrc)
			.SetInitActionInitializer();

	TRHIBufferInitializer<ElementType> Initializer = RHICmdList.CreateBufferInitializer(StagingDesc);
	Initializer.WriteArray(Elements);
	FBufferRHIRef Staging = Initializer.Finalize();

	RHICmdList.CopyBufferRegion(Pool.Buffer, sizeof(ElementType) * static_cast<uint64>(Offset), Staging, 0, sizeof(ElementType) * Elements.Num());
}

uint64 FMaterialCacheFieldProvider::GetResidentTableBytes(const FTableCounts& Counts)
{
	return Counts.Slots * sizeof(FMaterialCacheFieldBrickSlot)
		+ Counts.Blocks * sizeof(FMaterialCacheFieldBrickBlock)
		+ Counts.Moments * sizeof(FMaterialCacheFieldBrickMomentsRecord)
		+ Counts.Mips * sizeof(uint32);
}

void FMaterialCacheFieldProvider::GatherStrideDemand(const FMaterialCacheFieldBlobView& Blob, FResidency& InOutResidency)
{
	InOutResidency.Strides.Reset();
	InOutResidency.CellCount     = 0;
	InOutResidency.UnsharedCount = 0;

	for (const FMaterialCacheFieldBrickSlot& Slot : Blob.BrickTable)
	{
		if (Slot.Origin == MATERIAL_CACHE_FIELD_EMPTY_BRICK)
		{
			continue;
		}

		const uint64 AxisCellCount = 1ull << (Slot.Meta & MATERIAL_CACHE_FIELD_BRICK_LOG2N_MASK);
		const int32  Stride        = GetBrickStride(Slot.Meta);

		InOutResidency.CellCount     += AxisCellCount * AxisCellCount * AxisCellCount;
		InOutResidency.UnsharedCount += (Slot.Meta & MATERIAL_CACHE_FIELD_BRICK_UNSHARED) ? 1 : 0;

		FStrideDemand* Demand = InOutResidency.Strides.FindByPredicate([Stride](const FStrideDemand& Candidate)
		{
			return Candidate.Stride == Stride;
		});

		if (!Demand)
		{
			Demand = &InOutResidency.Strides.AddDefaulted_GetRef();
			Demand->Stride = Stride;
		}

		Demand->Count++;
	}

	InOutResidency.Strides.Sort([](const FStrideDemand& A, const FStrideDemand& B)
	{
		return A.Stride > B.Stride;
	});
}

int32 FMaterialCacheFieldProvider::GetFreeZ() const
{
	int32 Free = 0;
	for (const FFreeRange& Range : FreeZRanges)
	{
		Free += Range.Count;
	}

	return Free;
}

int32 FMaterialCacheFieldProvider::ComputeNeededZ(const TArray<FStrideDemand>& Demand, const FIntPoint& AtlasXY) const
{
	int32 NeededZ = 0;

	for (const FStrideDemand& Stride : Demand)
	{
		const FIntPoint PageCells(AtlasXY.X / Stride.Stride, AtlasXY.Y / Stride.Stride);
		if (PageCells.GetMin() <= 0)
		{
			return MAX_int32;
		}

		// Existing pages of the stride absorb what they can, grown to the candidate edge
		int32 FreeCells = 0;
		for (const FBrickPage& Page : Pages)
		{
			if (Page.Stride == Stride.Stride)
			{
				FreeCells += Page.FreeCells.Num() + PageCells.X * PageCells.Y - Page.Cells.X * Page.Cells.Y;
			}
		}

		const int32 Remaining = Stride.Count - FreeCells;
		if (Remaining > 0)
		{
			NeededZ += FMath::DivideAndRoundUp(Remaining, PageCells.X * PageCells.Y) * Stride.Stride;
		}
	}

	return NeededZ;
}

FIntVector FMaterialCacheFieldProvider::ChooseGrownAtlasSize(const TArray<FStrideDemand>& Demand, int32 NeededZ) const
{
	const int32 MaxAxis   = GetAtlasMaxAxis();
	const int32 EdgeXY    = FMath::Max(AtlasSize.X, AtlasSize.Y);
	const int32 UsedZ     = AtlasSize.Z - GetFreeZ();
	const int32 Geometric = AtlasSize.Z / GMaterialCacheFieldAtlasGrowthDenominator * GMaterialCacheFieldAtlasGrowthNumerator;

	// Deeper first
	if (NeededZ != MAX_int32)
	{
		const int32 Depth = AlignUp(FMath::Max(UsedZ + NeededZ, Geometric), MATERIAL_CACHE_FIELD_ATLAS_GROW_ALIGNMENT_Z);
		if (Depth <= FMath::Min(MaxAxis, GMaterialCacheFieldAtlasMaxDepthRatio * EdgeXY))
		{
			return FIntVector(AtlasSize.X, AtlasSize.Y, Depth);
		}
	}

	// Wider, the pages gain cells as the edge grows
	for (int32 Edge = EdgeXY + MATERIAL_CACHE_FIELD_ATLAS_GROW_ALIGNMENT_XY; Edge <= MaxAxis; Edge += MATERIAL_CACHE_FIELD_ATLAS_GROW_ALIGNMENT_XY)
	{
		const int32 NeededAtEdge = ComputeNeededZ(Demand, FIntPoint(Edge, Edge));
		if (NeededAtEdge == MAX_int32)
		{
			continue;
		}

		const int32 Depth = AlignUp(FMath::Max(UsedZ + NeededAtEdge, AtlasSize.Z), MATERIAL_CACHE_FIELD_ATLAS_GROW_ALIGNMENT_Z);
		if (Depth <= FMath::Min(MaxAxis, GMaterialCacheFieldAtlasMaxDepthRatio * Edge))
		{
			return FIntVector(Edge, Edge, Depth);
		}
	}

	return FIntVector(MaxAxis, MaxAxis, MaxAxis);
}

void FMaterialCacheFieldProvider::CreateAtlasIfNeeded(const TArray<FStrideDemand>& Demand)
{
	if (AtlasTexture.IsValid())
	{
		return;
	}

	const int32 MaxAxis   = GetAtlasMaxAxis();
	const int32 MaxStride = Demand.IsEmpty() ? 0 : Demand[0].Stride;
	const int32 Edge      = FMath::Clamp(
		AlignUp(FMath::Max(CVarMaterialCacheFieldAtlasInitialSize.GetValueOnAnyThread(), MaxStride), MATERIAL_CACHE_FIELD_ATLAS_GROW_ALIGNMENT_XY),
		MATERIAL_CACHE_FIELD_ATLAS_GROW_ALIGNMENT_XY,
		MaxAxis
	);

	// Sized for the first field, then grown like any other step
	AtlasSize = FIntVector(Edge, Edge, 0);

	const int32 NeededZ = ComputeNeededZ(Demand, FIntPoint(Edge, Edge));
	FIntVector  Size    = ChooseGrownAtlasSize(Demand, NeededZ);
	Size.Z = FMath::Clamp(Size.Z, MATERIAL_CACHE_FIELD_ATLAS_GROW_ALIGNMENT_Z, MaxAxis);

	RecreateAtlas(Size);
}

bool FMaterialCacheFieldProvider::RecreateAtlas(const FIntVector& NewSize)
{
	const FRHITextureCreateDesc CreateDesc =
		FRHITextureCreateDesc::Create3D(TEXT("MaterialCache.FieldAtlas"), NewSize.X, NewSize.Y, NewSize.Z, GMaterialCacheFieldAtlasFormat)
			.SetFlags(ETextureCreateFlags::ShaderResource)
			.SetInitialState(ERHIAccess::SRVMask);

	FRHICommandListImmediate& RHICmdList = FRHICommandListImmediate::Get();

	FTextureRHIRef Grown = RHICmdList.CreateTexture(CreateDesc);
	if (!Grown.IsValid())
	{
		return false;
	}

	if (AtlasTexture.IsValid())
	{
		// Placed bricks never move, so the old contents are the new contents
		FRHICopyTextureInfo CopyInfo;
		CopyInfo.Size = AtlasSize;

		const FRHITransitionInfo ToCopy[] = {
			FRHITransitionInfo(AtlasTexture.GetReference(), ERHIAccess::SRVMask, ERHIAccess::CopySrc),
			FRHITransitionInfo(Grown.GetReference(), ERHIAccess::SRVMask, ERHIAccess::CopyDest)
		};

		RHICmdList.Transition(MakeArrayView(ToCopy));
		RHICmdList.CopyTexture(AtlasTexture, Grown, CopyInfo);
		RHICmdList.Transition(FRHITransitionInfo(Grown.GetReference(), ERHIAccess::CopyDest, ERHIAccess::SRVMask));

		UE_LOGF(LogRenderer, Display,
			"Material cache field atlas grown from %dx%dx%d to %dx%dx%d (%ls)",
			AtlasSize.X, AtlasSize.Y, AtlasSize.Z, NewSize.X, NewSize.Y, NewSize.Z,
			*FormatMemory(Grown->GetDesc().CalcMemorySizeEstimate()));
	}

	const FIntVector OldSize = AtlasSize;
	AtlasTexture = MoveTemp(Grown);
	AtlasSize    = NewSize;

	FreeRange(FreeZRanges, static_cast<uint32>(OldSize.Z), NewSize.Z - OldSize.Z);

	if (NewSize.X != OldSize.X || NewSize.Y != OldSize.Y)
	{
		ExtendPagesToAtlasXY();
	}

	return true;
}

bool FMaterialCacheFieldProvider::EnsureAtlasCapacity(const TArray<FStrideDemand>& Demand)
{
	CreateAtlasIfNeeded(Demand);

	if (!AtlasTexture.IsValid())
	{
		return false;
	}

	for (;;)
	{
		const int32 NeededZ = ComputeNeededZ(Demand, FIntPoint(AtlasSize.X, AtlasSize.Y));
		if (NeededZ <= GetFreeZ())
		{
			return true;
		}

		// Released fields go before the texture grows
		if (EvictOne())
		{
			continue;
		}

		const FIntVector Grown = ChooseGrownAtlasSize(Demand, NeededZ);
		if (Grown == AtlasSize)
		{
			return false;
		}

		return RecreateAtlas(Grown);
	}
}

void FMaterialCacheFieldProvider::CreateEntryBufferOrResize()
{
	const uint64 MinBufferSize = sizeof(UE::HLSL::FMaterialCacheFieldEntry) * Entries.Num();

	if (EntryBuffer.IsValid() && EntryBuffer->GetDesc().Size >= MinBufferSize)
	{
		return;
	}

	const uint32 ElementCount = FMath::Max(GMaterialCacheFieldEntryBufferMinElements, static_cast<uint32>(Entries.Num() * GMaterialCacheFieldEntryBufferGrowth));

	EntryBuffer = FRHICommandListImmediate::Get().CreateBuffer(
		FRHIBufferCreateDesc::CreateStructured<FUintVector4>(TEXT("MaterialCache.FieldEntryBuffer"), ElementCount * MATERIAL_CACHE_FIELD_ENTRY_UINT4S)
			.AddUsage(EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::ShaderResource)
			.DetermineInitialState()
	);

	EntryBufferSRV = FRHICommandListImmediate::Get().CreateShaderResourceView(
		EntryBuffer,
		FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(EntryBuffer)
	);

	bEntriesDirty = true;
}

void FMaterialCacheFieldProvider::ExtendPage(FBrickPage& Page, const FIntPoint& Cells)
{
	for (int32 y = Cells.Y - 1; y >= 0; --y)
	{
		for (int32 x = Cells.X - 1; x >= 0; --x)
		{
			if (x >= Page.Cells.X || y >= Page.Cells.Y)
			{
				Page.FreeCells.Add(PackPageCell(x, y));
			}
		}
	}

	Page.Cells = Cells;
}

void FMaterialCacheFieldProvider::ExtendPagesToAtlasXY()
{
	for (FBrickPage& Page : Pages)
	{
		ExtendPage(Page, FIntPoint(AtlasSize.X / Page.Stride, AtlasSize.Y / Page.Stride));
	}
}

bool FMaterialCacheFieldProvider::TryAddPage(int32 Stride)
{
	const FIntPoint Cells(AtlasSize.X / Stride, AtlasSize.Y / Stride);
	if (Cells.GetMin() <= 0)
	{
		return false;
	}

	uint32 ZOrigin = 0;
	if (!AllocateRange(FreeZRanges, Stride, ZOrigin))
	{
		return false;
	}

	FBrickPage& Page = Pages.AddDefaulted_GetRef();
	Page.Stride  = Stride;
	Page.ZOrigin = static_cast<int32>(ZOrigin);

	ExtendPage(Page, Cells);

	return true;
}

bool FMaterialCacheFieldProvider::GrowAtlasForStride(int32 Stride)
{
	const int32 MaxAxis = GetAtlasMaxAxis();
	const int32 EdgeXY  = FMath::Max(AtlasSize.X, AtlasSize.Y);

	const bool bCanGrowZ     = AtlasSize.Z < MaxAxis;
	const bool bCanGrowXY    = EdgeXY < MaxAxis;
	const bool bStrideFitsXY = Stride <= FMath::Min(AtlasSize.X, AtlasSize.Y);

	FIntVector NewSize = AtlasSize;

	if (bCanGrowZ && bStrideFitsXY)
	{
		NewSize.Z = FMath::Min(MaxAxis, AlignUp(AtlasSize.Z + Stride, MATERIAL_CACHE_FIELD_ATLAS_GROW_ALIGNMENT_Z));
	}
	else if (bCanGrowXY)
	{
		const int32 Wanted = FMath::Max(EdgeXY + MATERIAL_CACHE_FIELD_ATLAS_GROW_ALIGNMENT_XY, Stride);
		const int32 Edge   = FMath::Min(MaxAxis, AlignUp(Wanted, MATERIAL_CACHE_FIELD_ATLAS_GROW_ALIGNMENT_XY));

		NewSize.X = Edge;
		NewSize.Y = Edge;
	}
	else
	{
		return false;
	}

	return RecreateAtlas(NewSize);
}

bool FMaterialCacheFieldProvider::AllocateBrickCell(int32 Stride, FIntVector& OutOrigin)
{
	if (!AtlasTexture.IsValid())
	{
		return false;
	}

	for (;;)
	{
		for (FBrickPage& Page : Pages)
		{
			if (Page.Stride != Stride || Page.FreeCells.IsEmpty())
			{
				continue;
			}

			const FIntPoint Cell = UnpackPageCell(Page.FreeCells.Pop(EAllowShrinking::No));
			Page.LiveCells++;

			OutOrigin = FIntVector(Cell.X * Stride, Cell.Y * Stride, Page.ZOrigin);
			return true;
		}

		if (TryAddPage(Stride))
		{
			continue;
		}

		// Pre-sizing left no room, the last resort step
		if (!GrowAtlasForStride(Stride))
		{
			return false;
		}
	}
}

void FMaterialCacheFieldProvider::FreeBrickCell(const FIntVector& Origin, int32 Stride)
{
	for (int32 i = 0; i < Pages.Num(); ++i)
	{
		FBrickPage& Page = Pages[i];
		if (Page.ZOrigin != Origin.Z || Page.Stride != Stride)
		{
			continue;
		}

		Page.LiveCells--;

		if (Page.LiveCells == 0)
		{
			FreeRange(FreeZRanges, static_cast<uint32>(Page.ZOrigin), Page.Stride);
			Pages.RemoveAtSwap(i);
		}
		else
		{
			Page.FreeCells.Add(PackPageCell(Origin.X / Stride, Origin.Y / Stride));
		}

		return;
	}

	ensureMsgf(false, TEXT("Material cache field brick at %d,%d,%d with stride %d belongs to no page"), Origin.X, Origin.Y, Origin.Z, Stride);
}

bool FMaterialCacheFieldProvider::AllocateBricks(const FMaterialCacheFieldBlobView& Blob, TArray<FMaterialCacheFieldBrickSlot>& OutSlots, TArray<FPlacedBrick>& OutPlaced, uint64& OutTexels)
{
	OutTexels = 0;
	OutSlots.SetNumUninitialized(Blob.BrickTable.Num());
	OutPlaced.Reset();

	for (int32 i = 0; i < Blob.BrickTable.Num(); ++i)
	{
		const FMaterialCacheFieldBrickSlot& Baked = Blob.BrickTable[i];

		FMaterialCacheFieldBrickSlot& Slot = OutSlots[i];
		Slot = Baked;

		if (Baked.Origin == MATERIAL_CACHE_FIELD_EMPTY_BRICK)
		{
			continue;
		}

		const int32 Stride = GetBrickStride(Baked.Meta);

		FIntVector Origin;
		if (!AllocateBrickCell(Stride, Origin))
		{
			FreeBricks(OutPlaced);
			OutPlaced.Reset();
			return false;
		}

		Slot.Origin = PackMaterialCacheFieldBrickOrigin(Origin);
		OutTexels  += static_cast<uint64>(Stride) * Stride * Stride;

		FPlacedBrick& Placed = OutPlaced.AddDefaulted_GetRef();
		Placed.Origin = Slot.Origin;
		Placed.Meta   = Baked.Meta;
	}

	return true;
}

void FMaterialCacheFieldProvider::FreeBricks(const TArray<FPlacedBrick>& Placed)
{
	for (const FPlacedBrick& Brick : Placed)
	{
		FreeBrickCell(UnpackMaterialCacheFieldBrickOrigin(Brick.Origin), GetBrickStride(Brick.Meta));
	}
}

void FMaterialCacheFieldProvider::UploadFieldBricks(FRHICommandListImmediate& RHICmdList, const FMaterialCacheFieldDesc& Desc, const FMaterialCacheFieldBlobView& Blob, const TArray<FMaterialCacheFieldBrickSlot>& Slots)
{
	TArray<int32, TInlineAllocator<16>> Strides;

	for (const FMaterialCacheFieldBrickSlot& Baked : Blob.BrickTable)
	{
		if (Baked.Origin != MATERIAL_CACHE_FIELD_EMPTY_BRICK)
		{
			Strides.AddUnique(GetBrickStride(Baked.Meta));
		}
	}

	for (int32 Stride : Strides)
	{
		FIntVector RunSource = FIntVector::ZeroValue;
		FIntVector RunDest   = FIntVector::ZeroValue;
		int32      RunCount  = 0;

		for (int32 i = 0; i < Blob.BrickTable.Num(); ++i)
		{
			const FMaterialCacheFieldBrickSlot& Baked = Blob.BrickTable[i];
			if (Baked.Origin == MATERIAL_CACHE_FIELD_EMPTY_BRICK || GetBrickStride(Baked.Meta) != Stride)
			{
				continue;
			}

			const FIntVector Source = UnpackMaterialCacheFieldBrickOrigin(Baked.Origin);
			const FIntVector Dest   = UnpackMaterialCacheFieldBrickOrigin(Slots[i].Origin);
			const FIntVector Step(RunCount * Stride, 0, 0);

			if (RunCount > 0 && Source == RunSource + Step && Dest == RunDest + Step)
			{
				RunCount++;
				continue;
			}

			UploadBrickRun(RHICmdList, AtlasTexture, Desc.AtlasSize, Blob.Payload.GetData(), RunSource, RunDest, Stride, RunCount);

			RunSource = Source;
			RunDest   = Dest;
			RunCount  = 1;
		}

		UploadBrickRun(RHICmdList, AtlasTexture, Desc.AtlasSize, Blob.Payload.GetData(), RunSource, RunDest, Stride, RunCount);
	}
}

void FMaterialCacheFieldProvider::ReleaseResidency(FResidency& Residency)
{
	// The dispatcher owns the read buffer, so the request just goes
	if (Residency.State == EResidencyState::Loading)
	{
		Residency.Load.Read.Cancel();
		Residency.Load = FMaterialCacheFieldBulkRequest();
	}

	if (Residency.State != EResidencyState::Resident)
	{
		return;
	}

	FreeBricks(Residency.PlacedBricks);
	FreePoolRange(BrickTablePool, Residency.Tables.Slots, Residency.Counts.Slots);
	FreePoolRange(BrickBlocksPool, Residency.Tables.Blocks, Residency.Counts.Blocks);
	FreePoolRange(BrickMomentsPool, Residency.Tables.Moments, Residency.Counts.Moments);
	FreePoolRange(OccupancyMipsPool, Residency.Tables.Mips, Residency.Counts.Mips);

	Residency.PlacedBricks.Empty();
	Residency.AtlasTexels = 0;
	Residency.State       = EResidencyState::Pending;
}

bool FMaterialCacheFieldProvider::EvictOne()
{
	FGuid Victim;
	uint64 Oldest = MAX_uint64;

	for (const TPair<FGuid, FResidency>& Pair : Fields)
	{
		if (Pair.Value.RefCount == 0 && Pair.Value.State == EResidencyState::Resident && Pair.Value.LastUse < Oldest)
		{
			Oldest = Pair.Value.LastUse;
			Victim = Pair.Key;
		}
	}

	if (!Victim.IsValid())
	{
		return false;
	}

	FResidency& Residency = Fields[Victim];
	ReleaseResidency(Residency);
	Fields.Remove(Victim);

	RefreshEntries(Victim);
	ResidencyGeneration++;

	return true;
}

bool FMaterialCacheFieldProvider::Place(FRHICommandListImmediate& RHICmdList, FResidency& Residency, TConstArrayView<uint8> Bytes)
{
	const FMaterialCacheFieldData& Field = *Residency.Field;
	const FMaterialCacheFieldDesc& Desc  = Field.Desc;

	FMaterialCacheFieldBlobView Blob;
	if (!ParseMaterialCacheFieldBlob(Bytes, Blob))
	{
		UE_LOGF(LogRenderer, Error, "Material cache field %ls carries a malformed blob of %d bytes", *Field.Guid.ToString(), Bytes.Num());
		return false;
	}

	const int64 ExpectedPayload = static_cast<int64>(Desc.AtlasSize.X) * Desc.AtlasSize.Y * Desc.AtlasSize.Z * GetAtlasTexelBytes();
	const int64 ExpectedSlots   = static_cast<int64>(Desc.BrickGrid.X) * Desc.BrickGrid.Y * Desc.BrickGrid.Z;
	if (Blob.Payload.Num() != ExpectedPayload || Blob.BrickTable.Num() != ExpectedSlots)
	{
		UE_LOGF(LogRenderer, Error, "Material cache field %ls blob does not match its descriptor", *Field.Guid.ToString());
		return false;
	}

	GatherStrideDemand(Blob, Residency);
	EnsureAtlasCapacity(Residency.Strides);

	// Tables
	Residency.Counts.Slots   = Blob.BrickTable.Num();
	Residency.Counts.Blocks  = Blob.BrickBlocks.Num();
	Residency.Counts.Moments = Blob.BrickMoments.Num();
	Residency.Counts.Mips    = Blob.OccupancyMips.Num();

	AllocatePoolRange(BrickTablePool, Residency.Counts.Slots, Residency.Tables.Slots);
	AllocatePoolRange(BrickBlocksPool, Residency.Counts.Blocks, Residency.Tables.Blocks);
	AllocatePoolRange(BrickMomentsPool, Residency.Counts.Moments, Residency.Tables.Moments);
	AllocatePoolRange(OccupancyMipsPool, Residency.Counts.Mips, Residency.Tables.Mips);

	// Bricks
	TArray<FMaterialCacheFieldBrickSlot> Slots;
	if (!AllocateBricks(Blob, Slots, Residency.PlacedBricks, Residency.AtlasTexels))
	{
		FreePoolRange(BrickTablePool, Residency.Tables.Slots, Residency.Counts.Slots);
		FreePoolRange(BrickBlocksPool, Residency.Tables.Blocks, Residency.Counts.Blocks);
		FreePoolRange(BrickMomentsPool, Residency.Tables.Moments, Residency.Counts.Moments);
		FreePoolRange(OccupancyMipsPool, Residency.Tables.Mips, Residency.Counts.Mips);

		UE_LOGF(
			LogRenderer, Error,
			"Material cache field atlas at %dx%dx%d cannot place a field of %d bricks and cannot grow past %d texels per axis (r.MaterialCache.FieldAtlasMaxSize)",
			AtlasSize.X, AtlasSize.Y, AtlasSize.Z, Blob.BrickTable.Num(), GetAtlasMaxAxis()
		);

		return false;
	}

	// Device
	GrowPoolBuffer<FMaterialCacheFieldBrickSlot>(RHICmdList, BrickTablePool, TEXT("MaterialCache.FieldBrickTable"));
	GrowPoolBuffer<FMaterialCacheFieldBrickBlock>(RHICmdList, BrickBlocksPool, TEXT("MaterialCache.FieldBrickBlocks"));
	GrowPoolBuffer<FMaterialCacheFieldBrickMomentsRecord>(RHICmdList, BrickMomentsPool, TEXT("MaterialCache.FieldBrickMoments"));
	GrowPoolBuffer<uint32>(RHICmdList, OccupancyMipsPool, TEXT("MaterialCache.FieldOccupancyMips"));

	UploadPoolRange(RHICmdList, BrickTablePool, Residency.Tables.Slots, MakeConstArrayView(Slots), TEXT("MaterialCache.HostFieldBrickTable"));
	UploadPoolRange(RHICmdList, BrickBlocksPool, Residency.Tables.Blocks, Blob.BrickBlocks, TEXT("MaterialCache.HostFieldBrickBlocks"));
	UploadPoolRange(RHICmdList, BrickMomentsPool, Residency.Tables.Moments, Blob.BrickMoments, TEXT("MaterialCache.HostFieldBrickMoments"));
	UploadPoolRange(RHICmdList, OccupancyMipsPool, Residency.Tables.Mips, Blob.OccupancyMips, TEXT("MaterialCache.HostFieldOccupancyMips"));

	UploadFieldBricks(RHICmdList, Desc, Blob, Slots);

	Residency.BlobBytes = Bytes.Num();
	Residency.State     = EResidencyState::Resident;

	return true;
}

void FMaterialCacheFieldProvider::RefreshEntries(const FGuid& Guid)
{
	for (int32 i = 0; i < EntryFields.Num(); ++i)
	{
		const TSharedPtr<const FMaterialCacheFieldData>& Field = EntryFields[i];
		if (!Field.IsValid() || Field->Guid != Guid)
		{
			continue;
		}

		UE::HLSL::FMaterialCacheFieldEntry Entry;
		FMemory::Memzero(Entry);

		const FResidency* It = Fields.Find(Guid);
		if (It && It->State == EResidencyState::Resident)
		{
			Entry = PackFieldEntry(Field->Desc, Field->LocalToWorld, It->Tables, Field->PrimitiveTagOffset);
		}

		Entries[i]    = Entry;
		bEntriesDirty = true;
	}
}

FMaterialCacheFieldProvider::FMemoryUsage FMaterialCacheFieldProvider::ComputeMemoryUsage() const
{
	const uint64 TexelBytes = GetAtlasTexelBytes();

	FMemoryUsage Usage;

	if (AtlasTexture.IsValid())
	{
		Usage.AtlasTextureBytes = AtlasTexture->GetDesc().CalcMemorySizeEstimate();
	}

	if (EntryBuffer.IsValid())
	{
		Usage.EntryBufferBytes = EntryBuffer->GetDesc().Size;
	}

	const FPool* Pools[] = { &BrickTablePool, &BrickBlocksPool, &BrickMomentsPool, &OccupancyMipsPool };
	for (const FPool* Pool : Pools)
	{
		if (Pool->Buffer.IsValid())
		{
			Usage.BrickTableBufferBytes += Pool->Buffer->GetDesc().Size;
		}

		Usage.PoolBytes += Pool->FreeRanges.GetAllocatedSize();
	}

	Usage.PoolBytes +=
		  Entries.GetAllocatedSize()
		+ EntryFields.GetAllocatedSize()
		+ FreeZRanges.GetAllocatedSize()
		+ Pages.GetAllocatedSize()
		+ Fields.GetAllocatedSize();

	for (const FBrickPage& Page : Pages)
	{
		Usage.PoolBytes += Page.FreeCells.GetAllocatedSize();
	}

	for (const TPair<FGuid, FResidency>& Pair : Fields)
	{
		const FResidency& Residency = Pair.Value;
		if (!Residency.Field.IsValid())
		{
			continue;
		}

		Usage.PoolBytes     += Residency.PlacedBricks.GetAllocatedSize() + Residency.Strides.GetAllocatedSize();
		Usage.SnapshotBytes += sizeof(FMaterialCacheFieldData) + (Residency.Field->Footprint.IsValid() ? Residency.Field->Footprint->Nodes.GetAllocatedSize() : 0);
		Usage.LoadBytes     += (Residency.State == EResidencyState::Loading && Residency.Field->Bulk.IsValid()) ? Residency.Field->Bulk->GetBlobBytes() : 0;

		if (Residency.Field->Bulk.IsValid())
		{
			Usage.BulkResidentBytes += Residency.Field->Bulk->GetResidentBytes();
		}

		if (Residency.State == EResidencyState::Resident)
		{
			Usage.AtlasResidentBytes      += Residency.AtlasTexels * TexelBytes;
			Usage.BrickTableResidentBytes += GetResidentTableBytes(Residency.Counts);
		}
	}

	return Usage;
}

void FMaterialCacheFieldProvider::UpdateMemoryStats()
{
#if STATS
	const FMemoryUsage Usage = ComputeMemoryUsage();

	const int64 AtlasUnusedBytes = FMath::Max<int64>(0, static_cast<int64>(Usage.AtlasTextureBytes) - static_cast<int64>(Usage.AtlasResidentBytes));
	const int64 BrickTableUnusedBytes = FMath::Max<int64>(0, static_cast<int64>(Usage.BrickTableBufferBytes) - static_cast<int64>(Usage.BrickTableResidentBytes));

	AtlasResidentStat.Set(Usage.AtlasResidentBytes + Usage.BrickTableResidentBytes);
	AtlasUnusedStat.Set(AtlasUnusedBytes);
	BrickTableUnusedStat.Set(BrickTableUnusedBytes);
	EntryBufferStat.Set(Usage.EntryBufferBytes);
	SnapshotStat.Set(Usage.SnapshotBytes);
	LoadStat.Set(Usage.LoadBytes);
	PoolStat.Set(Usage.PoolBytes);
#endif // STATS
}

FMaterialCacheFieldUniformData FMaterialCacheFieldProvider::GetUniformData(const UMaterialCacheField* Field)
{
	FMaterialCacheFieldUniformData Out;

	if (!Field)
	{
		return Out;
	}

	FScopeLock Lock(&Mutex);

	const FResidency* It = Fields.Find(Field->Guid);
	if (!It || It->State != EResidencyState::Resident)
	{
		return Out;
	}

	const UE::HLSL::FMaterialCacheFieldEntry Entry = PackFieldEntry(
		Field->Desc,
		Field->LocalToWorld,
		It->Tables,
		Field->GetPrimitiveTagOffset()
	);

	static_assert(sizeof(Out.PackedEntry) == sizeof(Entry), "Packed field header does not fill the uniform slot");
	FMemory::Memcpy(Out.PackedEntry, &Entry, sizeof(Entry));

	return Out;
}

void FMaterialCacheFieldProvider::AddFieldInvalidationCallback(FMaterialCacheFieldProviderInvalidationDelegate Delegate, void* Baton)
{
	FScopeLock Lock(&Mutex);

	FInvalidationListener& Listener = InvalidationListeners.AddDefaulted_GetRef();
	Listener.Delegate = Delegate;
	Listener.Baton    = Baton;
}

void FMaterialCacheFieldProvider::RemoveFieldInvalidationCallbacks(void* Baton)
{
	FScopeLock Lock(&Mutex);

	InvalidationListeners.RemoveAll([Baton](const FInvalidationListener& Listener)
	{
		return Listener.Baton == Baton;
	});
}

void FMaterialCacheFieldProvider::BroadcastFieldInvalidation()
{
	TArray<FInvalidationListener> Listeners;

	{
		FScopeLock Lock(&Mutex);
		Listeners = InvalidationListeners;
	}

	for (const FInvalidationListener& Listener : Listeners)
	{
		Listener.Delegate(Listener.Baton);
	}
}

void FMaterialCacheFieldProvider::Register(const TSharedPtr<const FMaterialCacheFieldData>& Field)
{
	if (!Field.IsValid())
	{
		return;
	}

	FScopeLock Lock(&Mutex);

	// Still placed from an earlier registration?
	if (FResidency* It = Fields.Find(Field->Guid))
	{
		It->RefCount++;
		It->Field = Field;

		if (It->State == EResidencyState::Failed)
		{
			It->State = EResidencyState::Pending;
		}

		return;
	}

	FResidency& Residency = Fields.Add(Field->Guid);
	Residency.Field    = Field;
	Residency.RefCount = 1;
	Residency.State    = EResidencyState::Pending;
}

void FMaterialCacheFieldProvider::Unregister(const TSharedPtr<const FMaterialCacheFieldData>& Field)
{
	if (!Field.IsValid())
	{
		return;
	}

	FScopeLock Lock(&Mutex);

	FResidency* It = Fields.Find(Field->Guid);
	if (!It || --It->RefCount > 0)
	{
		return;
	}

	// Placed bricks stay until the space is needed
	if (It->State == EResidencyState::Resident)
	{
		It->LastUse = ++EvictionClock;
		return;
	}

	ReleaseResidency(*It);
	Fields.Remove(Field->Guid);
}

bool FMaterialCacheFieldProvider::GetBrickTableOffsets(const FGuid& Guid, FTableOffsets& OutOffsets)
{
	FScopeLock Lock(&Mutex);

	const FResidency* It = Fields.Find(Guid);
	if (!It || It->State != EResidencyState::Resident)
	{
		return false;
	}

	OutOffsets = It->Tables;
	return true;
}

uint32 FMaterialCacheFieldProvider::GetResidencyGeneration()
{
	FScopeLock Lock(&Mutex);

	return ResidencyGeneration;
}

void FMaterialCacheFieldProvider::SetFieldEntry(uint32 TagOffset, const TSharedPtr<const FMaterialCacheFieldData>& Field)
{
	FScopeLock Lock(&Mutex);

	if (Entries.Num() <= static_cast<int32>(TagOffset))
	{
		Entries.SetNumZeroed(static_cast<int32>(TagOffset) + 1);
		EntryFields.SetNum(static_cast<int32>(TagOffset) + 1);
	}

	UE::HLSL::FMaterialCacheFieldEntry Entry;
	FMemory::Memzero(Entry);

	if (Field.IsValid())
	{
		const FResidency* It = Fields.Find(Field->Guid);
		if (It && It->State == EResidencyState::Resident)
		{
			Entry = PackFieldEntry(Field->Desc, Field->LocalToWorld, It->Tables, Field->PrimitiveTagOffset);
		}
	}

	Entries[TagOffset]     = Entry;
	EntryFields[TagOffset] = Field;
	bEntriesDirty          = true;

	CreateEntryBufferOrResize();
}

bool FMaterialCacheFieldProvider::UpdateResidencies(FRHICommandListImmediate& RHICmdList)
{
	bool bResidencyChanged = false;

	TArray<FGuid, TInlineAllocator<16>> Unplaced;
	for (const TPair<FGuid, FResidency>& Pair : Fields)
	{
		if (Pair.Value.State == EResidencyState::Pending || Pair.Value.State == EResidencyState::Loading)
		{
			Unplaced.Add(Pair.Key);
		}
	}

	// Reads land, then the field is placed and its bytes dropped
	for (const FGuid& Guid : Unplaced)
	{
		FResidency& Residency = Fields[Guid];

		EMaterialCacheFieldBulkStatus Status = EMaterialCacheFieldBulkStatus::Failed;
		switch (Residency.State)
		{
		case EResidencyState::Pending:
			Status = Residency.Field->Bulk.IsValid() ? Residency.Field->Bulk->BeginRead(Residency.Load) : EMaterialCacheFieldBulkStatus::Failed;
			break;
		case EResidencyState::Loading:
			Status = FMaterialCacheFieldBulkSource::Poll(Residency.Load);
			break;
		default:
			break;
		}

		switch (Status)
		{
		case EMaterialCacheFieldBulkStatus::Pending:
			Residency.State = EResidencyState::Loading;
			break;
		case EMaterialCacheFieldBulkStatus::Ready:
			Residency.State = Place(RHICmdList, Residency, FMaterialCacheFieldBulkSource::GetBytes(Residency.Load)) ? EResidencyState::Resident : EResidencyState::Failed;
			Residency.Load = FMaterialCacheFieldBulkRequest();
			RefreshEntries(Guid);
			ResidencyGeneration++;
			bResidencyChanged = true;
			break;
		default:
			UE_LOGF(LogRenderer, Error, "Material cache field %ls has no readable bulk data", *Guid.ToString());
			Residency.State = EResidencyState::Failed;
			Residency.Load = FMaterialCacheFieldBulkRequest();
			break;
		}
	}

	return bResidencyChanged;
}

void FMaterialCacheFieldProvider::UploadEntries(FRHICommandListImmediate& RHICmdList)
{
	if (!bEntriesDirty || Entries.IsEmpty())
	{
		return;
	}

	// TODO: Currently all of them, scatter upload instead?
	const FRHIBufferCreateDesc CreateDesc =
		FRHIBufferCreateDesc::CreateStructured<UE::HLSL::FMaterialCacheFieldEntry>(TEXT("MaterialCache.HostFieldEntryBuffer"), Entries.Num())
			.AddUsage(EBufferUsageFlags::Static)
			.SetInitialState(ERHIAccess::CopySrc)
			.SetInitActionInitializer();

	TRHIBufferInitializer<UE::HLSL::FMaterialCacheFieldEntry> Initializer = RHICmdList.CreateBufferInitializer(CreateDesc);
	Initializer.WriteArray(MakeConstArrayView(Entries));
	FBufferRHIRef StagingBufferRHI = Initializer.Finalize();

	RHICmdList.CopyBufferRegion(
		EntryBuffer, 0,
		StagingBufferRHI, 0,
		sizeof(UE::HLSL::FMaterialCacheFieldEntry) * Entries.Num()
	);

	bEntriesDirty = false;
}

void FMaterialCacheFieldProvider::Update(FRDGBuilder& GraphBuilder)
{
	SCOPE_CYCLE_COUNTER(STAT_MaterialCache_FieldUpdate);

	bool bResidencyChanged = false;

	{
		FScopeLock Lock(&Mutex);

		bResidencyChanged = UpdateResidencies(GraphBuilder.RHICmdList);
		UploadEntries(GraphBuilder.RHICmdList);
		UpdateMemoryStats();
	}

	if (bResidencyChanged)
	{
		BroadcastFieldInvalidation();
	}
}

void FMaterialCacheFieldProvider::GetDebugVisualizeTagOffsets(TArray<uint32>& OutTagOffsets, int32 TargetFieldIndex)
{
	FScopeLock Lock(&Mutex);

	OutTagOffsets.Reset();

	for (const TPair<FGuid, FResidency>& Pair : Fields)
	{
		if (Pair.Value.State != EResidencyState::Resident || !Pair.Value.Field.IsValid())
		{
			continue;
		}

		const uint32 TagOffset = Pair.Value.Field->PrimitiveTagOffset;
		if (TagOffset == MATERIAL_CACHE_FIELD_INVALID_TAG || !Entries.IsValidIndex(static_cast<int32>(TagOffset)))
		{
			continue;
		}

		if ((Entries[TagOffset].PackedFlags & MATERIAL_CACHE_FIELD_FLAG_VALID) == 0)
		{
			continue;
		}

		OutTagOffsets.Add(TagOffset);
	}

	// Map order shifts with registrations, the target index needs a stable one
	OutTagOffsets.Sort();

	if (TargetFieldIndex == INDEX_NONE)
	{
		return;
	}

	if (!OutTagOffsets.IsValidIndex(TargetFieldIndex))
	{
		OutTagOffsets.Reset();
		return;
	}

	const uint32 Target = OutTagOffsets[TargetFieldIndex];
	OutTagOffsets.Reset();
	OutTagOffsets.Add(Target);
}

void FMaterialCacheFieldProvider::Report(FOutputDevice& Ar)
{
	FScopeLock Lock(&Mutex);

	const uint64       TexelBytes = GetAtlasTexelBytes();
	const FMemoryUsage Usage      = ComputeMemoryUsage();

	TArray<const FResidency*> Sorted;
	int32 ResidentCount  = 0;
	int32 LoadingCount   = 0;
	int32 EvictableCount = 0;

	for (const TPair<FGuid, FResidency>& Pair : Fields)
	{
		if (Pair.Value.Field.IsValid())
		{
			Sorted.Add(&Pair.Value);
			ResidentCount  += Pair.Value.State == EResidencyState::Resident ? 1 : 0;
			LoadingCount   += Pair.Value.State == EResidencyState::Loading || Pair.Value.State == EResidencyState::Pending ? 1 : 0;
			EvictableCount += Pair.Value.State == EResidencyState::Resident && Pair.Value.RefCount == 0 ? 1 : 0;
		}
	}

	// Tag order, so indices match r.MaterialCache.Field.Visualize.Target
	Sorted.Sort([](const FResidency& A, const FResidency& B)
	{
		return A.Field->PrimitiveTagOffset < B.Field->PrimitiveTagOffset;
	});

	Ar.Logf(
		TEXT("Material cache fields: %d registered, %d resident, %d loading, %d evictable, atlas %dx%dx%d in %d pages"),
		Sorted.Num(), ResidentCount, LoadingCount, EvictableCount, AtlasSize.X, AtlasSize.Y, AtlasSize.Z, Pages.Num()
	);

	Ar.Logf(
		TEXT("  Atlas %s of %s, tables %s of %s, entries %s, snapshots %s, loads in flight %s, pools %s, blobs in memory %s"),
		*FormatMemory(Usage.AtlasResidentBytes),
		*FormatMemory(Usage.AtlasTextureBytes),
		*FormatMemory(Usage.BrickTableResidentBytes),
		*FormatMemory(Usage.BrickTableBufferBytes),
		*FormatMemory(Usage.EntryBufferBytes),
		*FormatMemory(Usage.SnapshotBytes),
		*FormatMemory(Usage.LoadBytes),
		*FormatMemory(Usage.PoolBytes),
		*FormatMemory(Usage.BulkResidentBytes)
	);

	int32 TargetIndex = 0;

	for (const FResidency* Residency : Sorted)
	{
		const FMaterialCacheFieldData& Field = *Residency->Field;

		FString Strides;
		for (const FStrideDemand& Demand : Residency->Strides)
		{
			Strides += FString::Printf(TEXT(" %d^3:%d"), Demand.Stride, Demand.Count);
		}

		const bool   bResident   = Residency->State == EResidencyState::Resident;
		const uint32 TagOffset   = Field.PrimitiveTagOffset;
		const bool   bVisualized = bResident
			&& TagOffset != MATERIAL_CACHE_FIELD_INVALID_TAG
			&& Entries.IsValidIndex(static_cast<int32>(TagOffset))
			&& (Entries[TagOffset].PackedFlags & MATERIAL_CACHE_FIELD_FLAG_VALID) != 0;

		const FString Index          = bVisualized ? FString::FromInt(TargetIndex++) : FString(TEXT("-"));
		const uint64  TableBytes     = bResident ? GetResidentTableBytes(Residency->Counts) : 0;
		const FVector WorldSize      = GetMaterialCacheFieldWorldBounds(Field).GetSize();
		const int32   FootprintNodes = Field.Footprint.IsValid() ? Field.Footprint->Nodes.Num() : 0;
		const uint64  FootprintBytes = Field.Footprint.IsValid() ? Field.Footprint->Nodes.GetAllocatedSize() : 0;
		const int64   BulkBytes      = Field.Bulk.IsValid() ? Field.Bulk->GetBlobBytes() : 0;
		const int64   BulkResident   = Field.Bulk.IsValid() ? Field.Bulk->GetResidentBytes() : 0;

		Ar.Logf(
			TEXT("  [%s] Tag %u, %s, refs %d, %s, snapshot shared %d times"),
			*Index, TagOffset, *Field.Guid.ToString(), Residency->RefCount,
			GetStateName(Residency->State, bResident && Residency->RefCount == 0),
			Residency->Field.GetSharedReferenceCount()
		);

		Ar.Logf(
			TEXT("      Bricks: grid %dx%dx%d, %d of %d occupied, %d unshared, %d moments, strides%s"),
			Field.Desc.BrickGrid.X, Field.Desc.BrickGrid.Y, Field.Desc.BrickGrid.Z,
			Residency->PlacedBricks.Num(), Residency->Counts.Slots, Residency->UnsharedCount, Residency->Counts.Moments, *Strides
		);

		Ar.Logf(
			TEXT("      Cells: %llu resampled, footprint %d nodes (%s)"),
			Residency->CellCount, FootprintNodes, *FormatMemory(FootprintBytes)
		);

		Ar.Logf(
			TEXT("      Atlas %s, tables %s, blob %s (%s), world size %.0fx%.0fx%.0f, peer group %u"),
			*FormatMemory(Residency->AtlasTexels * TexelBytes),
			*FormatMemory(TableBytes),
			*FormatMemory(static_cast<uint64>(BulkBytes)),
			BulkResident > 0 ? TEXT("shared in memory") : TEXT("on disk"),
			WorldSize.X, WorldSize.Y, WorldSize.Z,
			Field.PeerGroup
		);
	}
}

FMaterialCacheFieldBindingData FMaterialCacheFieldProvider::GetBindingData()
{
	FScopeLock Lock(&Mutex);

	// Null where nothing is resident; substituting fallbacks is the binder's call, not the owner's
	FMaterialCacheFieldBindingData Out;
	Out.AtlasTexture   = AtlasTexture.GetReference();
	Out.EntryBufferSRV = EntryBufferSRV.GetReference();

	Out.BrickTableSRV    = BrickTablePool.BufferSRV.GetReference();
	Out.BrickBlocksSRV   = BrickBlocksPool.BufferSRV.GetReference();
	Out.BrickMomentsSRV  = BrickMomentsPool.BufferSRV.GetReference();
	Out.OccupancyMipsSRV = OccupancyMipsPool.BufferSRV.GetReference();

	if (AtlasSize.GetMin() > 0)
	{
		Out.InvAtlasSize = FVector3f(
			1.0f / static_cast<float>(AtlasSize.X),
			1.0f / static_cast<float>(AtlasSize.Y),
			1.0f / static_cast<float>(AtlasSize.Z)
		);
	}

	return Out;
}
