// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
static constexpr int32 GMaterialCacheFieldPoolGrowthNumerator = 3;
static constexpr int32 GMaterialCacheFieldPoolGrowthDenominator = 2;
static constexpr uint32 GMaterialCacheFieldEntryBufferMinElements = 512u;
static constexpr float GMaterialCacheFieldEntryBufferGrowth = 1.5f;
static constexpr int32 GMaterialCacheFieldOccupancyWordBits = 32;
static constexpr int32 GMaterialCacheFieldAtlasPlaneMinSize = 128;
static constexpr EPixelFormat GMaterialCacheFieldAtlasFormat = PF_G16R16;

DECLARE_MEMORY_STAT(TEXT("Field snapshots"), STAT_MaterialCacheCpu_FieldSnapshots, STATGROUP_MaterialCacheCPU);
DECLARE_MEMORY_STAT(TEXT("Field loads in flight"), STAT_MaterialCacheCpu_FieldLoads, STATGROUP_MaterialCacheCPU);
DECLARE_MEMORY_STAT(TEXT("Field host bookkeeping"), STAT_MaterialCacheCpu_FieldHost, STATGROUP_MaterialCacheCPU);

DECLARE_MEMORY_STAT_POOL(TEXT("Field dense volumes, resident"), STAT_MaterialCacheGpu_FieldDenseResident, STATGROUP_MaterialCacheGPU, FPlatformMemory::MCR_GPU);
DECLARE_MEMORY_STAT_POOL(TEXT("Field leaf bricks, resident"), STAT_MaterialCacheGpu_FieldBricksResident, STATGROUP_MaterialCacheGPU, FPlatformMemory::MCR_GPU);
DECLARE_MEMORY_STAT_POOL(TEXT("Field atlas, unused"), STAT_MaterialCacheGpu_FieldAtlasUnused, STATGROUP_MaterialCacheGPU, FPlatformMemory::MCR_GPU);
DECLARE_MEMORY_STAT_POOL(TEXT("Field grid tables, resident"), STAT_MaterialCacheGpu_FieldTablesResident, STATGROUP_MaterialCacheGPU, FPlatformMemory::MCR_GPU);
DECLARE_MEMORY_STAT_POOL(TEXT("Field leaf slots, resident"), STAT_MaterialCacheGpu_FieldSlotsResident, STATGROUP_MaterialCacheGPU, FPlatformMemory::MCR_GPU);
DECLARE_MEMORY_STAT_POOL(TEXT("Field pools, unused"), STAT_MaterialCacheGpu_FieldPoolsUnused, STATGROUP_MaterialCacheGPU, FPlatformMemory::MCR_GPU);
DECLARE_MEMORY_STAT_POOL(TEXT("Field entries"), STAT_MaterialCacheGpu_FieldEntries, STATGROUP_MaterialCacheGPU, FPlatformMemory::MCR_GPU);

DECLARE_CYCLE_STAT(TEXT("Field update"), STAT_MaterialCache_FieldUpdate, STATGROUP_MaterialCacheCPU);

static TAutoConsoleVariable<int32> CVarMaterialCacheFieldAtlasMaxSize(
	TEXT("r.MaterialCache.FieldAtlasMaxSize"),
	1024,
	TEXT("Ceiling in texels per axis on how far the material cache field atlas grows"),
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
	TEXT("Print every registered field with its memory"),
	FConsoleCommandWithOutputDeviceDelegate::CreateStatic(&ReportMaterialCacheFields)
);

static UE::HLSL::FMaterialCacheFieldEntry PackFieldEntry(const FMaterialCacheFieldDesc& Desc, const FTransform& LocalToWorld, const FMaterialCacheFieldProvider::FTableOffsets& Tables, const FIntVector& AtlasOrigin, uint32 TagOffset)
{
	checkf(Desc.CellGrid.GetMax() < MATERIAL_CACHE_FIELD_MAX_AXIS, TEXT("Field cell grid exceeds the packed header"));

	const bool bAxisAligned = LocalToWorld.GetRotation().IsIdentity(UE_KINDA_SMALL_NUMBER);
	const bool bSparse      = Desc.Storage == EMaterialCacheFieldStorage::Sparse;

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

	Out.InvExtentTimesCellGrid = FUintVector3(
		FMath::AsUInt(static_cast<float>(WorldInvExtent.X * Desc.CellGrid.X)),
		FMath::AsUInt(static_cast<float>(WorldInvExtent.Y * Desc.CellGrid.Y)),
		FMath::AsUInt(static_cast<float>(WorldInvExtent.Z * Desc.CellGrid.Z))
	);

	Out.PackedFlags = MATERIAL_CACHE_FIELD_FLAG_VALID
		| ((static_cast<uint32>(Desc.PayloadKind) & 0x7) << 8)
		| (bAxisAligned ? 0u : MATERIAL_CACHE_FIELD_FLAG_PLACEMENT)
		| (bSparse ? MATERIAL_CACHE_FIELD_FLAG_SPARSE : 0u);

	Out.PackedCellGrid      = PackMaterialCacheFieldAxes(Desc.CellGrid);
	Out.TagOffset           = TagOffset;
	Out.MomentsBlocksOffset = Tables.Blocks;
	Out.MomentsOffset       = Tables.Moments;
	Out.LeafSlotsOffset     = Tables.LeafSlots;
	Out.OccupancyOffset     = Tables.Mips;
	Out.DenseOrigin         = PackMaterialCacheFieldAxes(AtlasOrigin);
	Out.DenseResolution     = PackMaterialCacheFieldAxes(Desc.DenseResolution) | (Desc.bDensePadded ? MATERIAL_CACHE_FIELD_DENSE_PADDED : 0u);

	Out.PlacementRow0 = FUintVector3::ZeroValue;
	Out.PlacementRow1 = FUintVector3::ZeroValue;
	Out.PlacementRow2 = FUintVector3::ZeroValue;
	Out.Pad1 = 0;
	Out.Pad2 = FUintVector4::ZeroValue;

	if (!bAxisAligned)
	{
		const FMatrix Rotation = FQuatRotationMatrix(LocalToWorld.GetRotation());

		const FVector Diagonal(
			WorldInvExtent.X * Desc.CellGrid.X,
			WorldInvExtent.Y * Desc.CellGrid.Y,
			WorldInvExtent.Z * Desc.CellGrid.Z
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
		MATERIAL_CACHE_FIELD_ATLAS_GROW_ALIGNMENT,
		MATERIAL_CACHE_FIELD_MAX_AXIS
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
	, DenseResidentStat(GET_STATFNAME(STAT_MaterialCacheGpu_FieldDenseResident), EMaterialCacheMemoryKind::Gpu)
	, BricksResidentStat(GET_STATFNAME(STAT_MaterialCacheGpu_FieldBricksResident), EMaterialCacheMemoryKind::Gpu)
	, PoolsUnusedStat(GET_STATFNAME(STAT_MaterialCacheGpu_FieldPoolsUnused), EMaterialCacheMemoryKind::Gpu)
	, TablesResidentStat(GET_STATFNAME(STAT_MaterialCacheGpu_FieldTablesResident), EMaterialCacheMemoryKind::Gpu)
	, SlotsResidentStat(GET_STATFNAME(STAT_MaterialCacheGpu_FieldSlotsResident), EMaterialCacheMemoryKind::Gpu)
	, EntryBufferStat(GET_STATFNAME(STAT_MaterialCacheGpu_FieldEntries), EMaterialCacheMemoryKind::Gpu)
	, SnapshotStat(GET_STATFNAME(STAT_MaterialCacheCpu_FieldSnapshots), EMaterialCacheMemoryKind::Cpu)
	, LoadStat(GET_STATFNAME(STAT_MaterialCacheCpu_FieldLoads), EMaterialCacheMemoryKind::Cpu)
	, HostStat(GET_STATFNAME(STAT_MaterialCacheCpu_FieldHost), EMaterialCacheMemoryKind::Cpu)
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

	// Exact on creation, geometric afterwards
	const int32 OldCount     = Pool.Buffer.IsValid() ? static_cast<int32>(Pool.Buffer->GetDesc().Size / sizeof(ElementType)) : 0;
	const int32 ElementCount = FMath::Max(Pool.Size, OldCount / GMaterialCacheFieldPoolGrowthDenominator * GMaterialCacheFieldPoolGrowthNumerator);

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
	return Counts.Blocks * sizeof(FMaterialCacheFieldMomentsBlock)
		+ Counts.Moments * sizeof(FMaterialCacheFieldMomentsRecord)
		+ Counts.Mips * sizeof(uint32);
}

uint64 FMaterialCacheFieldProvider::GetResidentSlotBytes(const FTableCounts& Counts)
{
	return Counts.LeafSlots * sizeof(FUintVector4);
}

uint64 FMaterialCacheFieldProvider::GetResidentBrickBytes(const FTableCounts& Counts)
{
	return static_cast<uint64>(Counts.Bricks) * MATERIAL_CACHE_FIELD_CELL_CORNERS * GetAtlasTexelBytes();
}

int32 FMaterialCacheFieldProvider::CountOccupiedCells(const FMaterialCacheFieldBlobView& Blob, const FIntVector& CellGrid)
{
	const int32 Words = FMath::DivideAndRoundUp(CellGrid.X * CellGrid.Y * CellGrid.Z, GMaterialCacheFieldOccupancyWordBits);

	// The finest occupancy mip leads the words
	int32 Count = 0;
	for (int32 i = 0; i < Words && i < Blob.OccupancyMips.Num(); ++i)
	{
		Count += FMath::CountBits(Blob.OccupancyMips[i]);
	}

	return Count;
}

uint32 FMaterialCacheFieldProvider::PackBrick(const FBrickLayout& Layout, uint32 Linear)
{
	const FIntVector Brick(
		Linear & ((1u << Layout.ShiftX) - 1u),
		(Linear >> Layout.ShiftX) & ((1u << Layout.ShiftY) - 1u),
		Linear >> (Layout.ShiftX + Layout.ShiftY)
	);

	return PackMaterialCacheFieldAxes(Brick);
}

uint32 FMaterialCacheFieldProvider::PackLayoutMeta(const FBrickLayout& Layout)
{
	return Layout.ShiftX | (Layout.ShiftY << MATERIAL_CACHE_FIELD_LEAF_LAYOUT_BITS);
}

static void TransposeMaterialCacheFieldLeafMasks(FUintVector4& Lo, FUintVector4& Hi)
{
	const uint32 Words[MATERIAL_CACHE_FIELD_LEAF_NODE_WORDS] = { Lo.Z, Lo.W, Hi.X, Hi.Y, Hi.Z, Hi.W };

	uint32 Split[MATERIAL_CACHE_FIELD_LEAF_MASK_WORDS] = {};
	uint32 Leaf[MATERIAL_CACHE_FIELD_LEAF_MASK_WORDS] = {};

	// Split masks back to back, then leaf masks, so the sampler addresses children by one masked popcount
	for (uint32 Node = 0; Node < MATERIAL_CACHE_FIELD_LEAF_SLOT_NODES; ++Node)
	{
		const uint32 Bits  = (Words[Node / MATERIAL_CACHE_FIELD_LEAF_NODES_PER_WORD] >> ((Node % MATERIAL_CACHE_FIELD_LEAF_NODES_PER_WORD) * MATERIAL_CACHE_FIELD_LEAF_NODE_BITS)) & MATERIAL_CACHE_FIELD_LEAF_NODE_MASK;
		const uint32 Shift = (Node % MATERIAL_CACHE_FIELD_LEAF_NODES_PER_MASK_WORD) * MATERIAL_CACHE_FIELD_LEAF_OCTANT_BITS;

		Split[Node / MATERIAL_CACHE_FIELD_LEAF_NODES_PER_MASK_WORD] |= (Bits & MATERIAL_CACHE_FIELD_LEAF_OCTANT_MASK) << Shift;
		Leaf[Node / MATERIAL_CACHE_FIELD_LEAF_NODES_PER_MASK_WORD]  |= (Bits >> MATERIAL_CACHE_FIELD_LEAF_OCTANT_BITS) << Shift;
	}

	Lo.Z = Split[0];
	Lo.W = Split[1];
	Hi.X = Split[2];
	Hi.Y = Leaf[0];
	Hi.Z = Leaf[1];
	Hi.W = Leaf[2];
}

int32 FMaterialCacheFieldProvider::GetLeafSlotLead(const FResidency& Residency)
{
	return Residency.Counts.LeafSlots > 0 ? MATERIAL_CACHE_FIELD_LEAF_TAG_SLOT_UINT4S : 0;
}

void FMaterialCacheFieldProvider::RelocateLeafSlots(TConstArrayView<FUintVector4> Baked, const FResidency& Residency, TArray<FUintVector4>& OutSlots) const
{
	OutSlots.Reset(GetLeafSlotLead(Residency) + Baked.Num());

	// The tag slot leads the table, so a grid entry finds the tag without the header
	if (GetLeafSlotLead(Residency) > 0)
	{
		OutSlots.Add(FUintVector4(Residency.Field->PrimitiveTagOffset, 0u, 0u, 0u));
		OutSlots.Add(FUintVector4::ZeroValue);
	}

	const int32 First = OutSlots.Num();
	OutSlots.Append(Baked.GetData(), Baked.Num());

	if (Residency.BrickLayout == INDEX_NONE)
	{
		return;
	}

	const FBrickLayout& Layout = BrickLayouts[Residency.BrickLayout];

	// Bases become pool indices and atlas bricks, so a slot samples without its header
	for (int32 i = First; i + 1 < OutSlots.Num(); i += MATERIAL_CACHE_FIELD_LEAF_UINT4S)
	{
		const uint32 Brick = Residency.BrickBase + OutSlots[i].X / MATERIAL_CACHE_FIELD_LEAF_UINT4S;

		switch (OutSlots[i].Y & MATERIAL_CACHE_FIELD_LEAF_KIND_MASK)
		{
		case MATERIAL_CACHE_FIELD_LEAF_KIND_EMPTY:
			break;
		case MATERIAL_CACHE_FIELD_LEAF_KIND_EXTENSION:
			OutSlots[i].X += Residency.Tables.LeafSlots;
			break;
		case MATERIAL_CACHE_FIELD_LEAF_KIND_COARSE:
			OutSlots[i].X = PackBrick(Layout, Brick);
			break;
		default:
			OutSlots[i].X = PackBrick(Layout, Brick);
			OutSlots[i].Y = MATERIAL_CACHE_FIELD_LEAF_KIND_TREE | (PackLayoutMeta(Layout) << MATERIAL_CACHE_FIELD_LEAF_META_SHIFT);
			TransposeMaterialCacheFieldLeafMasks(OutSlots[i], OutSlots[i + 1]);
			break;
		}
	}
}

void FMaterialCacheFieldProvider::AllocateTables(FResidency& Residency)
{
	AllocatePoolRange(MomentsBlocksPool, Residency.Counts.Blocks, Residency.Tables.Blocks);
	AllocatePoolRange(MomentsPool, Residency.Counts.Moments, Residency.Tables.Moments);
	AllocatePoolRange(OccupancyMipsPool, Residency.Counts.Mips, Residency.Tables.Mips);
	AllocatePoolRange(LeafSlotsPool, Residency.Counts.LeafSlots + GetLeafSlotLead(Residency), Residency.Tables.LeafSlots);

	Residency.Tables.LeafSlots += GetLeafSlotLead(Residency);
}

void FMaterialCacheFieldProvider::FreeTables(const FResidency& Residency)
{
	FreePoolRange(MomentsBlocksPool, Residency.Tables.Blocks, Residency.Counts.Blocks);
	FreePoolRange(MomentsPool, Residency.Tables.Moments, Residency.Counts.Moments);
	FreePoolRange(OccupancyMipsPool, Residency.Tables.Mips, Residency.Counts.Mips);
	FreePoolRange(LeafSlotsPool, Residency.Tables.LeafSlots - GetLeafSlotLead(Residency), Residency.Counts.LeafSlots + GetLeafSlotLead(Residency));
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
		// Placed volumes never move, so the old contents are the new contents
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

	return true;
}

bool FMaterialCacheFieldProvider::GrowAtlas(const FIntVector& Size)
{
	const int32 MaxAxis = GetAtlasMaxAxis();
	if (Size.GetMax() > MaxAxis)
	{
		return false;
	}

	int32 FreeZ = 0;
	for (const FFreeRange& Range : FreeZRanges)
	{
		FreeZ += Range.Count;
	}

	// Wide enough for the volume, deep enough for it after what is already placed, x and y powers of two so brick layouts shift by the row
	const int32 Geometric = AtlasSize.Z / GMaterialCacheFieldAtlasGrowthDenominator * GMaterialCacheFieldAtlasGrowthNumerator;
	const int32 NeededZ   = AtlasSize.Z - FreeZ + Size.Z;

	const FIntVector NewSize(
		FMath::Max(AtlasSize.X, static_cast<int32>(FMath::RoundUpToPowerOfTwo(FMath::Max(Size.X, MATERIAL_CACHE_FIELD_ATLAS_GROW_ALIGNMENT)))),
		FMath::Max(AtlasSize.Y, static_cast<int32>(FMath::RoundUpToPowerOfTwo(FMath::Max(Size.Y, MATERIAL_CACHE_FIELD_ATLAS_GROW_ALIGNMENT)))),
		FMath::Min(MaxAxis, AlignUp(FMath::Max(NeededZ, Geometric), MATERIAL_CACHE_FIELD_ATLAS_GROW_ALIGNMENT))
	);

	if (NewSize == AtlasSize || NewSize.GetMax() > MaxAxis)
	{
		return false;
	}

	return RecreateAtlas(NewSize);
}

bool FMaterialCacheFieldProvider::AllocateSlab(const FIntVector& Size, FIntVector& OutOrigin)
{
	uint32 Z = 0;
	if (!AtlasTexture.IsValid() || Size.X > AtlasSize.X || Size.Y > AtlasSize.Y || !AllocateRange(FreeZRanges, Size.Z, Z))
	{
		return false;
	}

	OutOrigin = FIntVector(0, 0, static_cast<int32>(Z));
	return true;
}

bool FMaterialCacheFieldProvider::AllocateDense(const FIntVector& Size, FIntVector& OutOrigin)
{
	for (;;)
	{
		if (AllocateSlab(Size, OutOrigin))
		{
			return true;
		}

		// Released fields go before the texture grows
		if (EvictOne())
		{
			continue;
		}

		if (!GrowAtlas(Size))
		{
			return false;
		}
	}
}

void FMaterialCacheFieldProvider::FreeDense(const FIntVector& Origin, const FIntVector& Size)
{
	FreeRange(FreeZRanges, static_cast<uint32>(Origin.Z), Size.Z);

	// Nothing left in the atlas, the next field sizes a fresh one
	if (FreeZRanges.Num() == 1 && FreeZRanges[0].Count == AtlasSize.Z)
	{
		AtlasTexture = nullptr;
		AtlasSize    = FIntVector::ZeroValue;
		FreeZRanges.Reset();
		BrickLayouts.Reset();
	}
}

void FMaterialCacheFieldProvider::UploadDense(FRHICommandListImmediate& RHICmdList, const FResidency& Residency, TConstArrayView<uint8> Payload)
{
	const FIntVector& Size       = Residency.DenseSize;
	const FIntVector& Origin     = Residency.AtlasOrigin;
	const uint32      TexelBytes = GetAtlasTexelBytes();

	const FUpdateTextureRegion3D Region(
		Origin.X, Origin.Y, Origin.Z,
		0, 0, 0,
		Size.X, Size.Y, Size.Z
	);

	RHICmdList.UpdateTexture3D(AtlasTexture, 0, Region, Size.X * TexelBytes, Size.X * Size.Y * TexelBytes, Payload.GetData());
}

FIntVector FMaterialCacheFieldProvider::GetBrickPlanes(int32 Count) const
{
	const int32 SizeX    = FMath::Max(AtlasSize.X, GMaterialCacheFieldAtlasPlaneMinSize);
	const int32 SizeY    = FMath::Max(AtlasSize.Y, GMaterialCacheFieldAtlasPlaneMinSize);
	const int32 PerPlane = (SizeX >> MATERIAL_CACHE_FIELD_LEAF_BRICK_LOG2) * (SizeY >> MATERIAL_CACHE_FIELD_LEAF_BRICK_LOG2);

	return FIntVector(SizeX, SizeY, FMath::DivideAndRoundUp(Count, PerPlane) * MATERIAL_CACHE_FIELD_LEAF_BRICK_SIZE);
}

bool FMaterialCacheFieldProvider::ClaimBrickPlanes(int32 Count)
{
	const FIntVector Planes = GetBrickPlanes(Count);

	FIntVector Origin;
	if (!AllocateSlab(Planes, Origin))
	{
		return false;
	}

	// Planes join the layout of their row width
	const uint32 ShiftX = FMath::FloorLog2(static_cast<uint32>(Planes.X >> MATERIAL_CACHE_FIELD_LEAF_BRICK_LOG2));
	const uint32 ShiftY = FMath::FloorLog2(static_cast<uint32>(Planes.Y >> MATERIAL_CACHE_FIELD_LEAF_BRICK_LOG2));

	int32 Index = BrickLayouts.IndexOfByPredicate([ShiftX, ShiftY](const FBrickLayout& Layout)
	{
		return Layout.ShiftX == ShiftX && Layout.ShiftY == ShiftY;
	});

	if (Index == INDEX_NONE)
	{
		Index = BrickLayouts.AddDefaulted();
		BrickLayouts[Index].ShiftX = ShiftX;
		BrickLayouts[Index].ShiftY = ShiftY;
	}

	const uint32 PlaneShift = ShiftX + ShiftY;
	FreeRange(BrickLayouts[Index].FreeRanges, static_cast<uint32>(Origin.Z >> MATERIAL_CACHE_FIELD_LEAF_BRICK_LOG2) << PlaneShift, (Planes.Z >> MATERIAL_CACHE_FIELD_LEAF_BRICK_LOG2) << PlaneShift);

	return true;
}

bool FMaterialCacheFieldProvider::AllocateBricks(FResidency& Residency)
{
	const int32 Count = Residency.Counts.Bricks;
	if (Count <= 0)
	{
		return true;
	}

	for (;;)
	{
		for (int32 i = 0; i < BrickLayouts.Num(); ++i)
		{
			if (AllocateRange(BrickLayouts[i].FreeRanges, Count, Residency.BrickBase))
			{
				Residency.BrickLayout = i;
				return true;
			}
		}

		// Free planes and released fields go before the texture grows
		if (ClaimBrickPlanes(Count) || EvictOne())
		{
			continue;
		}

		// Out of depth, wider planes carry more bricks
		const FIntVector Planes = GetBrickPlanes(Count);
		if (!GrowAtlas(Planes) && !GrowAtlas(FIntVector(Planes.X * 2, Planes.Y * 2, Planes.Z)))
		{
			return false;
		}
	}
}

void FMaterialCacheFieldProvider::FreeBricks(const FResidency& Residency)
{
	if (Residency.BrickLayout == INDEX_NONE)
	{
		return;
	}

	FreeRange(BrickLayouts[Residency.BrickLayout].FreeRanges, Residency.BrickBase, Residency.Counts.Bricks);
	ReleaseBrickPlanes(Residency.BrickLayout);
}

void FMaterialCacheFieldProvider::ReleaseBrickPlanes(int32 LayoutIndex)
{
	FBrickLayout& Layout     = BrickLayouts[LayoutIndex];
	const uint32  PlaneShift = Layout.ShiftX + Layout.ShiftY;

	// Whole free planes go back to the slab allocator
	TArray<FFreeRange, TInlineAllocator<4>> Planes;
	TArray<FFreeRange> Kept;

	for (const FFreeRange& Range : Layout.FreeRanges)
	{
		const uint32 End   = Range.Offset + Range.Count;
		const uint32 First = static_cast<uint32>(AlignUp(static_cast<int32>(Range.Offset), 1 << PlaneShift)) >> PlaneShift;
		const uint32 Last  = End >> PlaneShift;

		if (First >= Last)
		{
			Kept.Add(Range);
			continue;
		}

		if ((First << PlaneShift) > Range.Offset)
		{
			Kept.Add(FFreeRange { Range.Offset, static_cast<int32>((First << PlaneShift) - Range.Offset) });
		}

		if ((Last << PlaneShift) < End)
		{
			Kept.Add(FFreeRange { Last << PlaneShift, static_cast<int32>(End - (Last << PlaneShift)) });
		}

		Planes.Add(FFreeRange { First, static_cast<int32>(Last - First) });
	}

	Layout.FreeRanges = MoveTemp(Kept);

	for (const FFreeRange& Range : Planes)
	{
		FreeDense(FIntVector(0, 0, Range.Offset << MATERIAL_CACHE_FIELD_LEAF_BRICK_LOG2), FIntVector(0, 0, Range.Count << MATERIAL_CACHE_FIELD_LEAF_BRICK_LOG2));
	}
}

void FMaterialCacheFieldProvider::UploadBrickRect(FRHICommandListImmediate& RHICmdList, const FResidency& Residency, TConstArrayView<FUintVector4> Records, uint32 Plane, const FIntRect& Rect)
{
	const FBrickLayout& Layout     = BrickLayouts[Residency.BrickLayout];
	const FIntPoint     Size       = Rect.Size();
	const FIntVector    Texels     = FIntVector(Size.X, Size.Y, 1) * MATERIAL_CACHE_FIELD_LEAF_BRICK_SIZE;
	const uint32        TexelBytes = GetAtlasTexelBytes();

	TArray<uint32> Scratch;
	Scratch.SetNumUninitialized(Texels.X * Texels.Y * Texels.Z);

	// Corners x major into a two texel cube per brick
	for (int32 y = 0; y < Size.Y; ++y)
	{
		for (int32 x = 0; x < Size.X; ++x)
		{
			const uint32 Linear = (Plane << (Layout.ShiftX + Layout.ShiftY)) + (static_cast<uint32>(Rect.Min.Y + y) << Layout.ShiftX) + static_cast<uint32>(Rect.Min.X + x);
			const int32  Record = static_cast<int32>(Linear - Residency.BrickBase) * MATERIAL_CACHE_FIELD_LEAF_UINT4S;

			for (int32 Corner = 0; Corner < MATERIAL_CACHE_FIELD_CELL_CORNERS; ++Corner)
			{
				const int32 TexelX = x * MATERIAL_CACHE_FIELD_LEAF_BRICK_SIZE + (Corner >> 2);
				const int32 TexelY = y * MATERIAL_CACHE_FIELD_LEAF_BRICK_SIZE + ((Corner >> 1) & 1);
				const int32 TexelZ = Corner & 1;

				Scratch[(TexelZ * Texels.Y + TexelY) * Texels.X + TexelX] = Records[Record + Corner / 4][Corner % 4];
			}
		}
	}

	const FUpdateTextureRegion3D Region(
		Rect.Min.X * MATERIAL_CACHE_FIELD_LEAF_BRICK_SIZE, Rect.Min.Y * MATERIAL_CACHE_FIELD_LEAF_BRICK_SIZE, Plane * MATERIAL_CACHE_FIELD_LEAF_BRICK_SIZE,
		0, 0, 0,
		Texels.X, Texels.Y, Texels.Z
	);

	RHICmdList.UpdateTexture3D(AtlasTexture, 0, Region, Texels.X * TexelBytes, Texels.X * Texels.Y * TexelBytes, reinterpret_cast<const uint8*>(Scratch.GetData()));
}

void FMaterialCacheFieldProvider::UploadBricks(FRHICommandListImmediate& RHICmdList, const FResidency& Residency, TConstArrayView<FUintVector4> Records)
{
	if (Residency.BrickLayout == INDEX_NONE)
	{
		return;
	}

	const FBrickLayout& Layout     = BrickLayouts[Residency.BrickLayout];
	const int32         Width      = 1 << Layout.ShiftX;
	const uint32        PlaneShift = Layout.ShiftX + Layout.ShiftY;
	const uint32        End        = Residency.BrickBase + Residency.Counts.Bricks;

	// Per plane a partial head row, whole rows, then a partial tail row
	for (uint32 First = Residency.BrickBase; First < End;)
	{
		const uint32 Plane = First >> PlaneShift;
		const uint32 Last  = FMath::Min(End, (Plane + 1u) << PlaneShift) - 1u;

		const int32 HeadRow = static_cast<int32>((First >> Layout.ShiftX) & ((1u << Layout.ShiftY) - 1u));
		const int32 TailRow = static_cast<int32>((Last >> Layout.ShiftX) & ((1u << Layout.ShiftY) - 1u));
		const int32 HeadX   = static_cast<int32>(First & (Width - 1));
		const int32 TailX   = static_cast<int32>(Last & (Width - 1)) + 1;

		if (HeadRow == TailRow)
		{
			UploadBrickRect(RHICmdList, Residency, Records, Plane, FIntRect(HeadX, HeadRow, TailX, HeadRow + 1));
		}
		else
		{
			UploadBrickRect(RHICmdList, Residency, Records, Plane, FIntRect(HeadX, HeadRow, Width, HeadRow + 1));

			if (TailRow > HeadRow + 1)
			{
				UploadBrickRect(RHICmdList, Residency, Records, Plane, FIntRect(0, HeadRow + 1, Width, TailRow));
			}

			UploadBrickRect(RHICmdList, Residency, Records, Plane, FIntRect(0, TailRow, TailX, TailRow + 1));
		}

		First = Last + 1u;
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

	if (Residency.DenseSize.GetMin() > 0)
	{
		FreeDense(Residency.AtlasOrigin, Residency.DenseSize);
	}

	FreeBricks(Residency);
	FreeTables(Residency);

	Residency.DenseSize   = FIntVector::ZeroValue;
	Residency.BrickLayout = INDEX_NONE;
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

	const bool       bSparse         = Desc.Storage == EMaterialCacheFieldStorage::Sparse;
	const FIntVector DenseSize       = bSparse ? FIntVector::ZeroValue : GetMaterialCacheFieldDenseSize(Desc);
	const int64      ExpectedPayload = static_cast<int64>(DenseSize.X) * DenseSize.Y * DenseSize.Z * GetAtlasTexelBytes();
	const int64      ExpectedSlots   = bSparse ? static_cast<int64>(Desc.CellGrid.X) * Desc.CellGrid.Y * Desc.CellGrid.Z * MATERIAL_CACHE_FIELD_LEAF_UINT4S : 0;
	if (Blob.Payload.Num() != ExpectedPayload || Blob.LeafSlots.Num() < ExpectedSlots)
	{
		UE_LOGF(LogRenderer, Error, "Material cache field %ls blob does not match its descriptor", *Field.Guid.ToString());
		return false;
	}

	// Dense volume
	if (!bSparse && !AllocateDense(DenseSize, Residency.AtlasOrigin))
	{
		UE_LOGF(
			LogRenderer, Error,
			"Material cache field atlas at %dx%dx%d cannot place a %dx%dx%d volume and cannot grow past %d texels per axis (r.MaterialCache.FieldAtlasMaxSize)",
			AtlasSize.X, AtlasSize.Y, AtlasSize.Z, DenseSize.X, DenseSize.Y, DenseSize.Z, GetAtlasMaxAxis()
		);

		return false;
	}

	// Leaf bricks
	Residency.Counts.Bricks = Blob.LeafRecords.Num() / MATERIAL_CACHE_FIELD_LEAF_UINT4S;
	if (bSparse && !AllocateBricks(Residency))
	{
		UE_LOGF(
			LogRenderer, Error,
			"Material cache field atlas at %dx%dx%d cannot place %d leaf bricks and cannot grow past %d texels per axis (r.MaterialCache.FieldAtlasMaxSize)",
			AtlasSize.X, AtlasSize.Y, AtlasSize.Z, Residency.Counts.Bricks, GetAtlasMaxAxis()
		);

		return false;
	}

	Residency.DenseSize     = DenseSize;
	Residency.OccupiedCount = CountOccupiedCells(Blob, Desc.CellGrid);

	// Tables
	Residency.Counts.Blocks    = Blob.MomentsBlocks.Num();
	Residency.Counts.Moments   = Blob.Moments.Num();
	Residency.Counts.Mips      = Blob.OccupancyMips.Num();
	Residency.Counts.LeafSlots = Blob.LeafSlots.Num();
	AllocateTables(Residency);

	TArray<FUintVector4> LeafSlots;
	RelocateLeafSlots(Blob.LeafSlots, Residency, LeafSlots);

	// Device
	GrowPoolBuffer<FMaterialCacheFieldMomentsBlock>(RHICmdList, MomentsBlocksPool, TEXT("MaterialCache.FieldMomentsBlocks"));
	GrowPoolBuffer<FMaterialCacheFieldMomentsRecord>(RHICmdList, MomentsPool, TEXT("MaterialCache.FieldMoments"));
	GrowPoolBuffer<uint32>(RHICmdList, OccupancyMipsPool, TEXT("MaterialCache.FieldOccupancyMips"));
	GrowPoolBuffer<FUintVector4>(RHICmdList, LeafSlotsPool, TEXT("MaterialCache.FieldLeafSlots"));

	UploadPoolRange(RHICmdList, MomentsBlocksPool, Residency.Tables.Blocks, Blob.MomentsBlocks, TEXT("MaterialCache.HostFieldMomentsBlocks"));
	UploadPoolRange(RHICmdList, MomentsPool, Residency.Tables.Moments, Blob.Moments, TEXT("MaterialCache.HostFieldMoments"));
	UploadPoolRange(RHICmdList, OccupancyMipsPool, Residency.Tables.Mips, Blob.OccupancyMips, TEXT("MaterialCache.HostFieldOccupancyMips"));
	UploadPoolRange(RHICmdList, LeafSlotsPool, Residency.Tables.LeafSlots - GetLeafSlotLead(Residency), MakeConstArrayView(LeafSlots), TEXT("MaterialCache.HostFieldLeafSlots"));

	if (bSparse)
	{
		UploadBricks(RHICmdList, Residency, Blob.LeafRecords);
	}
	else
	{
		UploadDense(RHICmdList, Residency, Blob.Payload);
	}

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
			Entry = PackFieldEntry(Field->Desc, Field->LocalToWorld, It->Tables, It->AtlasOrigin, Field->PrimitiveTagOffset);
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

	const FPool* Pools[] = { &MomentsBlocksPool, &MomentsPool, &OccupancyMipsPool, &LeafSlotsPool };
	for (const FPool* Pool : Pools)
	{
		if (Pool->Buffer.IsValid())
		{
			Usage.PoolBufferBytes += Pool->Buffer->GetDesc().Size;
		}

		Usage.HostBytes += Pool->FreeRanges.GetAllocatedSize();
	}

	for (const FBrickLayout& Layout : BrickLayouts)
	{
		Usage.HostBytes += Layout.FreeRanges.GetAllocatedSize();
	}

	Usage.HostBytes +=
		  Entries.GetAllocatedSize()
		+ EntryFields.GetAllocatedSize()
		+ FreeZRanges.GetAllocatedSize()
		+ BrickLayouts.GetAllocatedSize()
		+ Fields.GetAllocatedSize();

	for (const TPair<FGuid, FResidency>& Pair : Fields)
	{
		const FResidency& Residency = Pair.Value;
		if (!Residency.Field.IsValid())
		{
			continue;
		}

		Usage.SnapshotBytes += sizeof(FMaterialCacheFieldData) + (Residency.Field->Footprint.IsValid() ? Residency.Field->Footprint->Nodes.GetAllocatedSize() : 0);
		Usage.LoadBytes     += (Residency.State == EResidencyState::Loading && Residency.Field->Bulk.IsValid()) ? Residency.Field->Bulk->GetBlobBytes() : 0;

		if (Residency.Field->Bulk.IsValid())
		{
			Usage.BulkResidentBytes += Residency.Field->Bulk->GetResidentBytes();
		}

		if (Residency.State == EResidencyState::Resident)
		{
			Usage.DenseResidentBytes  += static_cast<uint64>(Residency.DenseSize.X) * Residency.DenseSize.Y * Residency.DenseSize.Z * TexelBytes;
			Usage.BricksResidentBytes += GetResidentBrickBytes(Residency.Counts);
			Usage.TablesResidentBytes += GetResidentTableBytes(Residency.Counts);
			Usage.SlotsResidentBytes  += GetResidentSlotBytes(Residency.Counts);
		}
	}

	return Usage;
}

void FMaterialCacheFieldProvider::UpdateMemoryStats()
{
#if STATS
	const FMemoryUsage Usage = ComputeMemoryUsage();

	const int64 AtlasUnusedBytes = FMath::Max<int64>(0, static_cast<int64>(Usage.AtlasTextureBytes) - static_cast<int64>(Usage.DenseResidentBytes + Usage.BricksResidentBytes));
	const int64 PoolsUnusedBytes = FMath::Max<int64>(0, static_cast<int64>(Usage.PoolBufferBytes) - static_cast<int64>(Usage.TablesResidentBytes + Usage.SlotsResidentBytes));

	DenseResidentStat.Set(Usage.DenseResidentBytes);
	BricksResidentStat.Set(Usage.BricksResidentBytes);
	AtlasUnusedStat.Set(AtlasUnusedBytes);
	TablesResidentStat.Set(Usage.TablesResidentBytes);
	SlotsResidentStat.Set(Usage.SlotsResidentBytes);
	PoolsUnusedStat.Set(PoolsUnusedBytes);
	EntryBufferStat.Set(Usage.EntryBufferBytes);
	SnapshotStat.Set(Usage.SnapshotBytes);
	LoadStat.Set(Usage.LoadBytes);
	HostStat.Set(Usage.HostBytes);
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
		It->AtlasOrigin,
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

	// Placed data stays until the space is needed
	if (It->State == EResidencyState::Resident)
	{
		It->LastUse = ++EvictionClock;
		return;
	}

	ReleaseResidency(*It);
	Fields.Remove(Field->Guid);
}

bool FMaterialCacheFieldProvider::GetTableOffsets(const FGuid& Guid, FTableOffsets& OutOffsets)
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
			Entry = PackFieldEntry(Field->Desc, Field->LocalToWorld, It->Tables, It->AtlasOrigin, Field->PrimitiveTagOffset);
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
		TEXT("Material cache fields: %d registered, %d resident, %d loading, %d evictable, atlas %dx%dx%d"),
		Sorted.Num(), ResidentCount, LoadingCount, EvictableCount, AtlasSize.X, AtlasSize.Y, AtlasSize.Z
	);

	Ar.Logf(
		TEXT("  Atlas: dense %s and bricks %s of %s, pools: tables %s and slots %s of %s, entries %s, snapshots %s, loads in flight %s, host %s, blobs in memory %s"),
		*FormatMemory(Usage.DenseResidentBytes),
		*FormatMemory(Usage.BricksResidentBytes),
		*FormatMemory(Usage.AtlasTextureBytes),
		*FormatMemory(Usage.TablesResidentBytes),
		*FormatMemory(Usage.SlotsResidentBytes),
		*FormatMemory(Usage.PoolBufferBytes),
		*FormatMemory(Usage.EntryBufferBytes),
		*FormatMemory(Usage.SnapshotBytes),
		*FormatMemory(Usage.LoadBytes),
		*FormatMemory(Usage.HostBytes),
		*FormatMemory(Usage.BulkResidentBytes)
	);

	int32 TargetIndex = 0;

	for (const FResidency* Residency : Sorted)
	{
		const FMaterialCacheFieldData& Field = *Residency->Field;
		const FMaterialCacheFieldDesc& Desc  = Field.Desc;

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
			TEXT("      Cells: grid %dx%dx%d, %d occupied, %d moments, tables %s, footprint %d nodes (%s)"),
			Desc.CellGrid.X, Desc.CellGrid.Y, Desc.CellGrid.Z,
			Residency->OccupiedCount, Residency->Counts.Moments, *FormatMemory(TableBytes), FootprintNodes, *FormatMemory(FootprintBytes)
		);

		switch (Desc.Storage)
		{
		case EMaterialCacheFieldStorage::Sparse:
		{
			const uint32 PlaneShift = Residency->BrickLayout != INDEX_NONE ? BrickLayouts[Residency->BrickLayout].ShiftX + BrickLayouts[Residency->BrickLayout].ShiftY : 0u;

			Ar.Logf(
				TEXT("      Sparse: %d slots (%s), %d bricks (%s) from atlas z %u"),
				Residency->Counts.LeafSlots / MATERIAL_CACHE_FIELD_LEAF_UINT4S, *FormatMemory(GetResidentSlotBytes(Residency->Counts)),
				Residency->Counts.Bricks, *FormatMemory(GetResidentBrickBytes(Residency->Counts)),
				(Residency->BrickBase >> PlaneShift) << MATERIAL_CACHE_FIELD_LEAF_BRICK_LOG2
			);
			break;
		}
		default:
			Ar.Logf(
				TEXT("      Dense: %dx%dx%d cells, %s, %dx%dx%d texels at %d,%d,%d (%s)"),
				Desc.DenseResolution.X, Desc.DenseResolution.Y, Desc.DenseResolution.Z,
				Desc.bDensePadded ? TEXT("padded") : TEXT("shared"),
				Residency->DenseSize.X, Residency->DenseSize.Y, Residency->DenseSize.Z,
				Residency->AtlasOrigin.X, Residency->AtlasOrigin.Y, Residency->AtlasOrigin.Z,
				*FormatMemory(static_cast<uint64>(Residency->DenseSize.X) * Residency->DenseSize.Y * Residency->DenseSize.Z * TexelBytes)
			);
			break;
		}

		Ar.Logf(
			TEXT("      Blob %s (%s), world size %.0fx%.0fx%.0f, peer group %u"),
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
	Out.AtlasTexture     = AtlasTexture.GetReference();
	Out.EntryBufferSRV   = EntryBufferSRV.GetReference();
	Out.MomentsBlocksSRV = MomentsBlocksPool.BufferSRV.GetReference();
	Out.MomentsSRV       = MomentsPool.BufferSRV.GetReference();
	Out.OccupancyMipsSRV = OccupancyMipsPool.BufferSRV.GetReference();
	Out.LeafSlotsSRV     = LeafSlotsPool.BufferSRV.GetReference();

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
