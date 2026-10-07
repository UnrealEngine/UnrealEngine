// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialCache/MaterialCacheFieldProvider.h"
#include "MaterialCache/MaterialCacheStats.h"
#include "LogRenderer.h"
#include "Containers/ArrayView.h"
#include "HAL/IConsoleManager.h"
#include "Math/DoubleFloat.h"
#include "Math/QuatRotationTranslationMatrix.h"
#include "Math/UnitConversion.h"
#include "RHI.h"
#include "RHICommandList.h"
#include "RHITransition.h"
#include "RenderGraphBuilder.h"
#include "Stats/Stats.h"

static FMaterialCacheFieldProvider* GMaterialCacheFieldProvider = nullptr;

DECLARE_MEMORY_STAT(TEXT("Field payloads"), STAT_MaterialCacheCpu_FieldPayloads, STATGROUP_MaterialCacheCPU);
DECLARE_MEMORY_STAT(TEXT("Field pools"), STAT_MaterialCacheCpu_FieldPools, STATGROUP_MaterialCacheCPU);

DECLARE_MEMORY_STAT_POOL(TEXT("Field atlas, resident fields"), STAT_MaterialCacheGpu_FieldAtlasResident, STATGROUP_MaterialCacheGPU, FPlatformMemory::MCR_GPU);
DECLARE_MEMORY_STAT_POOL(TEXT("Field atlas, unused"), STAT_MaterialCacheGpu_FieldAtlasUnused, STATGROUP_MaterialCacheGPU, FPlatformMemory::MCR_GPU);
DECLARE_MEMORY_STAT_POOL(TEXT("Field brick table, unused"), STAT_MaterialCacheGpu_FieldBrickTableUnused, STATGROUP_MaterialCacheGPU, FPlatformMemory::MCR_GPU);
DECLARE_MEMORY_STAT_POOL(TEXT("Field entries"), STAT_MaterialCacheGpu_FieldEntries, STATGROUP_MaterialCacheGPU, FPlatformMemory::MCR_GPU);

DECLARE_CYCLE_STAT(TEXT("Field update"), STAT_MaterialCache_FieldUpdate, STATGROUP_MaterialCacheCPU);

static TAutoConsoleVariable<int32> CVarMaterialCacheFieldAtlasInitialSize(
	TEXT("r.MaterialCache.FieldAtlasInitialSize"),
	64,
	TEXT("Edge length in texels the shared material cache volumetric field atlas is first allocated at"),
	ECVF_RenderThreadSafe | ECVF_ReadOnly
);

static TAutoConsoleVariable<int32> CVarMaterialCacheFieldAtlasMaxSize(
	TEXT("r.MaterialCache.FieldAtlasMaxSize"),
	1024,
	TEXT("Ceiling in texels per axis on how far the shared material cache volumetric field atlas grows"),
	ECVF_RenderThreadSafe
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

static uint32 PackBrickOrigin(const FIntVector& Origin)
{
	return (static_cast<uint32>(Origin.X) & MATERIAL_CACHE_FIELD_BRICK_SLOT_MASK)
		| ((static_cast<uint32>(Origin.Y) & MATERIAL_CACHE_FIELD_BRICK_SLOT_MASK) << MATERIAL_CACHE_FIELD_BRICK_SLOT_BITS)
		| ((static_cast<uint32>(Origin.Z) & MATERIAL_CACHE_FIELD_BRICK_SLOT_MASK) << (2 * MATERIAL_CACHE_FIELD_BRICK_SLOT_BITS));
}

static FIntVector UnpackBrickOrigin(uint32 Packed)
{
	return FIntVector(
		Packed & MATERIAL_CACHE_FIELD_BRICK_SLOT_MASK,
		(Packed >> MATERIAL_CACHE_FIELD_BRICK_SLOT_BITS) & MATERIAL_CACHE_FIELD_BRICK_SLOT_MASK,
		(Packed >> (2 * MATERIAL_CACHE_FIELD_BRICK_SLOT_BITS)) & MATERIAL_CACHE_FIELD_BRICK_SLOT_MASK
	);
}

static uint32 PackPageCell(int32 X, int32 Y)
{
	return static_cast<uint32>(X) | (static_cast<uint32>(Y) << MATERIAL_CACHE_FIELD_PAGE_CELL_SHIFT);
}

static FIntPoint UnpackPageCell(uint32 Cell)
{
	return FIntPoint(Cell & MATERIAL_CACHE_FIELD_PAGE_CELL_MASK, Cell >> MATERIAL_CACHE_FIELD_PAGE_CELL_SHIFT);
}

static void UploadBrickRun(FRHICommandListImmediate& RHICmdList, FRHITexture* Atlas, const FMaterialCacheFieldData& Field, const FIntVector& Source, const FIntVector& Dest, int32 Stride, int32 Count)
{
	if (Count <= 0)
	{
		return;
	}

	const FIntVector& Box = Field.Desc.AtlasSize;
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
		Field.Payload.GetData() + SourceTexel * TexelBytes
	);
}

template <typename ElementType>
static void CreatePoolBufferOrResize(FBufferRHIRef& Buffer, FRHIShaderResourceViewRef& SRV, const TCHAR* Name, int32 Count)
{
	const uint64 MinBufferSize = sizeof(ElementType) * static_cast<uint64>(Count);

	if (Count <= 0 || (Buffer.IsValid() && Buffer->GetDesc().Size >= MinBufferSize))
	{
		return;
	}

	Buffer = FRHICommandListImmediate::Get().CreateBuffer(
		FRHIBufferCreateDesc::CreateStructured<ElementType>(Name, static_cast<uint32>(Count))
			.AddUsage(EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::ShaderResource)
			.DetermineInitialState()
	);

	SRV = FRHICommandListImmediate::Get().CreateShaderResourceView(
		Buffer,
		FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(Buffer)
	);
}

template <typename ElementType>
static void UploadPool(FRHICommandListImmediate& RHICmdList, FRHIBuffer* Buffer, const TArray<ElementType>& Host, const TCHAR* Name)
{
	if (!Buffer || Host.IsEmpty())
	{
		return;
	}

	const FRHIBufferCreateDesc StagingDesc =
		FRHIBufferCreateDesc::CreateStructured<ElementType>(Name, Host.Num())
			.AddUsage(EBufferUsageFlags::Static)
			.SetInitialState(ERHIAccess::CopySrc)
			.SetInitActionInitializer();

	TRHIBufferInitializer<ElementType> Initializer = RHICmdList.CreateBufferInitializer(StagingDesc);
	Initializer.WriteArray(MakeConstArrayView(Host));
	FBufferRHIRef Staging = Initializer.Finalize();

	RHICmdList.CopyBufferRegion(Buffer, 0, Staging, 0, sizeof(ElementType) * Host.Num());
}

static FString FormatMemory(uint64 Bytes)
{
	const FNumericUnit<double> Quantized = FUnitConversion::QuantizeUnitsToBestFit(static_cast<double>(Bytes), EUnit::Bytes);
	return FString::Printf(TEXT("%.2f %s"), Quantized.Value, FUnitConversion::GetUnitDisplayString(Quantized.Units));
}

FMaterialCacheFieldProvider::FMaterialCacheFieldProvider()
	: AtlasUnusedStat(GET_STATFNAME(STAT_MaterialCacheGpu_FieldAtlasUnused), EMaterialCacheMemoryKind::Gpu)
	, AtlasResidentStat(GET_STATFNAME(STAT_MaterialCacheGpu_FieldAtlasResident), EMaterialCacheMemoryKind::Gpu)
	, BrickTableUnusedStat(GET_STATFNAME(STAT_MaterialCacheGpu_FieldBrickTableUnused), EMaterialCacheMemoryKind::Gpu)
	, EntryBufferStat(GET_STATFNAME(STAT_MaterialCacheGpu_FieldEntries), EMaterialCacheMemoryKind::Gpu)
	, PayloadStat(GET_STATFNAME(STAT_MaterialCacheCpu_FieldPayloads), EMaterialCacheMemoryKind::Cpu)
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

void FMaterialCacheFieldProvider::CreateAtlasIfNeeded()
{
	if (AtlasTexture.IsValid())
	{
		return;
	}

	const int32 MaxAxis = GetAtlasMaxAxis();
	const int32 Edge    = FMath::Clamp(
		AlignUp(CVarMaterialCacheFieldAtlasInitialSize.GetValueOnAnyThread(), MATERIAL_CACHE_FIELD_ATLAS_GROW_ALIGNMENT_XY),
		MATERIAL_CACHE_FIELD_ATLAS_GROW_ALIGNMENT_XY,
		MaxAxis
	);

	RecreateAtlas(FIntVector(Edge, Edge, Edge));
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

void FMaterialCacheFieldProvider::CreateEntryBufferOrResize()
{
	const uint64 MinBufferSize = sizeof(UE::HLSL::FMaterialCacheFieldEntry) * Entries.Num();

	if (EntryBuffer.IsValid() && EntryBuffer->GetDesc().Size >= MinBufferSize)
	{
		return;
	}

	const uint32 ElementCount = FMath::Max(512u, static_cast<uint32>(Entries.Num() * 1.5f));

	EntryBuffer = FRHICommandListImmediate::Get().CreateBuffer(
		FRHIBufferCreateDesc::CreateStructured<FUintVector4>(TEXT("MaterialCache.FieldEntryBuffer"), ElementCount * MATERIAL_CACHE_FIELD_ENTRY_UINT4S)
			.AddUsage(EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::ShaderResource)
			.DetermineInitialState()
	);

	EntryBufferSRV = FRHICommandListImmediate::Get().CreateShaderResourceView(
		EntryBuffer,
		FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(EntryBuffer)
	);
}

void FMaterialCacheFieldProvider::CreateBrickTableBuffersOrResize()
{
	CreatePoolBufferOrResize<FMaterialCacheFieldBrickSlot>(BrickTableBuffer, BrickTableBufferSRV, TEXT("MaterialCache.FieldBrickTable"), BrickTable.Num());
	CreatePoolBufferOrResize<FMaterialCacheFieldBrickBlock>(BrickBlocksBuffer, BrickBlocksBufferSRV, TEXT("MaterialCache.FieldBrickBlocks"), BrickBlocks.Num());
	CreatePoolBufferOrResize<FMaterialCacheFieldBrickMomentsRecord>(BrickMomentsBuffer, BrickMomentsBufferSRV, TEXT("MaterialCache.FieldBrickMoments"), BrickMoments.Num());
	CreatePoolBufferOrResize<uint32>(OccupancyMipsBuffer, OccupancyMipsBufferSRV, TEXT("MaterialCache.FieldOccupancyMips"), OccupancyMips.Num());
}

template <typename ElementType>
bool FMaterialCacheFieldProvider::AllocatePoolRange(TArray<ElementType>& Pool, TArray<FFreeRange>& Ranges, int32 Count, uint32& OutOffset)
{
	if (Count <= 0)
	{
		OutOffset = 0;
		return true;
	}

	if (AllocateRange(Ranges, Count, OutOffset))
	{
		return true;
	}

	OutOffset = static_cast<uint32>(Pool.Num());
	Pool.AddUninitialized(Count);

	return true;
}

FMaterialCacheFieldProvider::FTableOffsets FMaterialCacheFieldProvider::GetTableOffsets(const FResidency& Residency)
{
	FTableOffsets Out;
	Out.Slots   = Residency.BrickTableOffset;
	Out.Blocks  = Residency.BrickBlocksOffset;
	Out.Moments = Residency.BrickMomentsOffset;
	Out.Mips    = Residency.OccupancyMipsOffset;
	return Out;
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
	CreateAtlasIfNeeded();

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

bool FMaterialCacheFieldProvider::AllocateBricks(const FMaterialCacheFieldData& Field, uint32 BrickTableOffset, uint64& OutTexels)
{
	OutTexels = 0;

	for (int32 i = 0; i < Field.BrickTable.Num(); ++i)
	{
		const FMaterialCacheFieldBrickSlot& Baked = Field.BrickTable[i];

		FMaterialCacheFieldBrickSlot& Slot = BrickTable[BrickTableOffset + i];
		Slot = Baked;

		if (Baked.Origin == MATERIAL_CACHE_FIELD_EMPTY_BRICK)
		{
			continue;
		}

		const int32 Stride = GetBrickStride(Baked.Meta);

		FIntVector Origin;
		if (!AllocateBrickCell(Stride, Origin))
		{
			Slot.Origin = MATERIAL_CACHE_FIELD_EMPTY_BRICK;
			FreeBricks(BrickTableOffset, i);
			return false;
		}

		Slot.Origin = PackBrickOrigin(Origin);
		OutTexels  += static_cast<uint64>(Stride) * Stride * Stride;
	}

	return true;
}

void FMaterialCacheFieldProvider::FreeBricks(uint32 BrickTableOffset, int32 Count)
{
	for (int32 i = 0; i < Count; ++i)
	{
		const FMaterialCacheFieldBrickSlot& Slot = BrickTable[BrickTableOffset + i];
		if (Slot.Origin == MATERIAL_CACHE_FIELD_EMPTY_BRICK)
		{
			continue;
		}

		FreeBrickCell(UnpackBrickOrigin(Slot.Origin), GetBrickStride(Slot.Meta));
	}
}

void FMaterialCacheFieldProvider::UploadFieldBricks(FRHICommandListImmediate& RHICmdList, const FMaterialCacheFieldData& Field, uint32 BrickTableOffset)
{
	TArray<int32, TInlineAllocator<16>> Strides;

	for (const FMaterialCacheFieldBrickSlot& Baked : Field.BrickTable)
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

		for (int32 i = 0; i < Field.BrickTable.Num(); ++i)
		{
			const FMaterialCacheFieldBrickSlot& Baked = Field.BrickTable[i];
			if (Baked.Origin == MATERIAL_CACHE_FIELD_EMPTY_BRICK || GetBrickStride(Baked.Meta) != Stride)
			{
				continue;
			}

			const FIntVector Source = UnpackBrickOrigin(Baked.Origin);
			const FIntVector Dest   = UnpackBrickOrigin(BrickTable[BrickTableOffset + i].Origin);
			const FIntVector Step(RunCount * Stride, 0, 0);

			if (RunCount > 0 && Source == RunSource + Step && Dest == RunDest + Step)
			{
				RunCount++;
				continue;
			}

			UploadBrickRun(RHICmdList, AtlasTexture, Field, RunSource, RunDest, Stride, RunCount);

			RunSource = Source;
			RunDest   = Dest;
			RunCount  = 1;
		}

		UploadBrickRun(RHICmdList, AtlasTexture, Field, RunSource, RunDest, Stride, RunCount);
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

	if (BrickTableBuffer.IsValid())
	{
		Usage.BrickTableBufferBytes += BrickTableBuffer->GetDesc().Size;
	}

	if (BrickBlocksBuffer.IsValid())
	{
		Usage.BrickTableBufferBytes += BrickBlocksBuffer->GetDesc().Size;
	}

	if (BrickMomentsBuffer.IsValid())
	{
		Usage.BrickTableBufferBytes += BrickMomentsBuffer->GetDesc().Size;
	}

	if (OccupancyMipsBuffer.IsValid())
	{
		Usage.BrickTableBufferBytes += OccupancyMipsBuffer->GetDesc().Size;
	}

	Usage.PoolBytes =
		  Entries.GetAllocatedSize()
		+ BrickTable.GetAllocatedSize()
		+ FreeBrickTableRanges.GetAllocatedSize()
		+ BrickBlocks.GetAllocatedSize()
		+ FreeBrickBlockRanges.GetAllocatedSize()
		+ BrickMoments.GetAllocatedSize()
		+ FreeBrickMomentsRanges.GetAllocatedSize()
		+ OccupancyMips.GetAllocatedSize()
		+ FreeOccupancyMipRanges.GetAllocatedSize()
		+ FreeZRanges.GetAllocatedSize()
		+ Pages.GetAllocatedSize()
		+ PendingUploads.GetAllocatedSize()
		+ Fields.GetAllocatedSize();

	for (const FBrickPage& Page : Pages)
	{
		Usage.PoolBytes += Page.FreeCells.GetAllocatedSize();
	}

	for (const TPair<FGuid, FResidency>& Pair : Fields)
	{
		if (!Pair.Value.Field.IsValid())
		{
			continue;
		}

		Usage.PayloadBytes += Pair.Value.Field->Payload.GetAllocatedSize();
		Usage.PayloadBytes += Pair.Value.Field->BrickTable.GetAllocatedSize();
		Usage.PayloadBytes += Pair.Value.Field->BrickBlocks.GetAllocatedSize();
		Usage.PayloadBytes += Pair.Value.Field->BrickMoments.GetAllocatedSize();
		Usage.PayloadBytes += Pair.Value.Field->OccupancyMips.GetAllocatedSize();

		if (Pair.Value.bResident)
		{
			Usage.AtlasResidentBytes      += Pair.Value.AtlasTexels * TexelBytes;
			Usage.BrickTableResidentBytes += Pair.Value.Field->BrickTable.Num() * sizeof(FMaterialCacheFieldBrickSlot);
			Usage.BrickTableResidentBytes += Pair.Value.Field->BrickBlocks.Num() * sizeof(FMaterialCacheFieldBrickBlock);
			Usage.BrickTableResidentBytes += Pair.Value.Field->BrickMoments.Num() * sizeof(FMaterialCacheFieldBrickMomentsRecord);
			Usage.BrickTableResidentBytes += Pair.Value.Field->OccupancyMips.Num() * sizeof(uint32);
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
	PayloadStat.Set(Usage.PayloadBytes);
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
	if (!It || !It->bResident)
	{
		return Out;
	}

	const UE::HLSL::FMaterialCacheFieldEntry Entry = PackFieldEntry(
		Field->Desc,
		Field->LocalToWorld,
		GetTableOffsets(*It),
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

	bool bResidencyChanged = false;

	{
		FScopeLock Lock(&Mutex);

		if (FResidency* It = Fields.Find(Field->Guid))
		{
			It->RefCount++;
			return;
		}

		bResidencyChanged = true;

		FResidency& Residency = Fields.Add(Field->Guid);
		Residency.Field       = Field;
		Residency.RefCount    = 1;

		// Try to allocate range
		if (!Field->BrickTable.IsEmpty() && AllocatePoolRange(BrickTable, FreeBrickTableRanges, Field->BrickTable.Num(), Residency.BrickTableOffset))
		{
			if (AllocateBricks(*Field, Residency.BrickTableOffset, Residency.AtlasTexels))
			{
				AllocatePoolRange(BrickBlocks, FreeBrickBlockRanges, Field->BrickBlocks.Num(), Residency.BrickBlocksOffset);
				AllocatePoolRange(BrickMoments, FreeBrickMomentsRanges, Field->BrickMoments.Num(), Residency.BrickMomentsOffset);
				AllocatePoolRange(OccupancyMips, FreeOccupancyMipRanges, Field->OccupancyMips.Num(), Residency.OccupancyMipsOffset);

				for (int32 i = 0; i < Field->BrickBlocks.Num(); ++i)
				{
					BrickBlocks[Residency.BrickBlocksOffset + i] = Field->BrickBlocks[i];
				}

				for (int32 i = 0; i < Field->BrickMoments.Num(); ++i)
				{
					BrickMoments[Residency.BrickMomentsOffset + i] = Field->BrickMoments[i];
				}

				for (int32 i = 0; i < Field->OccupancyMips.Num(); ++i)
				{
					OccupancyMips[Residency.OccupancyMipsOffset + i] = Field->OccupancyMips[i];
				}

				Residency.bResident = true;
				bBrickTableDirty    = true;

				CreateBrickTableBuffersOrResize();
				PendingUploads.Add(Field->Guid);
			}
			else
			{
				FreeRange(FreeBrickTableRanges, Residency.BrickTableOffset, Field->BrickTable.Num());
			}
		}

		if (!Residency.bResident)
		{
			UE_LOGF(
				LogRenderer, Error,
				"Material cache field atlas at %dx%dx%d cannot place a field of %d bricks and cannot grow past %d texels per axis (r.MaterialCache.FieldAtlasMaxSize)",
				AtlasSize.X, AtlasSize.Y, AtlasSize.Z, Field->BrickTable.Num(), GetAtlasMaxAxis()
			);
		}
	}

	if (bResidencyChanged)
	{
		BroadcastFieldInvalidation();
	}
}

void FMaterialCacheFieldProvider::Unregister(const TSharedPtr<const FMaterialCacheFieldData>& Field)
{
	if (!Field.IsValid())
	{
		return;
	}

	bool bResidencyChanged = false;

	{
		FScopeLock Lock(&Mutex);

		FResidency* It = Fields.Find(Field->Guid);
		if (!It)
		{
			return;
		}

		if (--It->RefCount > 0)
		{
			return;
		}

		const bool          bWasResident = It->bResident;
		const FTableOffsets Tables       = GetTableOffsets(*It);
		const int32         SlotCount    = It->Field->BrickTable.Num();
		const int32         BlockCount   = It->Field->BrickBlocks.Num();
		const int32         MomentsCount = It->Field->BrickMoments.Num();
		const int32         MipsCount    = It->Field->OccupancyMips.Num();

		Fields.Remove(Field->Guid);
		PendingUploads.Remove(Field->Guid);

		if (bWasResident)
		{
			FreeBricks(Tables.Slots, SlotCount);
			FreeRange(FreeBrickTableRanges, Tables.Slots, SlotCount);
			FreeRange(FreeBrickBlockRanges, Tables.Blocks, BlockCount);
			FreeRange(FreeBrickMomentsRanges, Tables.Moments, MomentsCount);
			FreeRange(FreeOccupancyMipRanges, Tables.Mips, MipsCount);
		}

		bResidencyChanged = true;
	}

	if (bResidencyChanged)
	{
		BroadcastFieldInvalidation();
	}
}

bool FMaterialCacheFieldProvider::GetBrickTableOffsets(const FGuid& Guid, FTableOffsets& OutOffsets)
{
	FScopeLock Lock(&Mutex);

	const FResidency* It = Fields.Find(Guid);
	if (!It || !It->bResident)
	{
		return false;
	}

	OutOffsets = GetTableOffsets(*It);
	return true;
}

void FMaterialCacheFieldProvider::SetFieldEntry(uint32 TagOffset, const TSharedPtr<const FMaterialCacheFieldData>& Field)
{
	FScopeLock Lock(&Mutex);

	if (Entries.Num() <= static_cast<int32>(TagOffset))
	{
		Entries.SetNumZeroed(static_cast<int32>(TagOffset) + 1);
	}

	UE::HLSL::FMaterialCacheFieldEntry Entry;
	FMemory::Memzero(Entry);

	if (Field.IsValid())
	{
		const FResidency* It = Fields.Find(Field->Guid);
		if (It && It->bResident)
		{
			Entry = PackFieldEntry(Field->Desc, Field->LocalToWorld, GetTableOffsets(*It), Field->PrimitiveTagOffset);
		}
	}

	Entries[TagOffset] = Entry;
	bEntriesDirty      = true;

	CreateEntryBufferOrResize();
}

void FMaterialCacheFieldProvider::Update(FRDGBuilder& GraphBuilder)
{
	SCOPE_CYCLE_COUNTER(STAT_MaterialCache_FieldUpdate);
	FScopeLock Lock(&Mutex);

	const uint32 TexelBytes = GetAtlasTexelBytes();

	// Handle uploads
	for (const FGuid& Guid : PendingUploads)
	{
		const FResidency* It = Fields.Find(Guid);
		if (!It || !It->bResident || !It->Field.IsValid())
		{
			continue;
		}

		const FMaterialCacheFieldData& Field = *It->Field;
		const FIntVector& Box = Field.Desc.AtlasSize;

		const int64 ExpectedBytes = static_cast<int64>(Box.X) * Box.Y * Box.Z * TexelBytes;
		if (!ensureMsgf(Field.Payload.Num() == ExpectedBytes, TEXT("Material cache field payload does not match its atlas size")))
		{
			continue;
		}

		UploadFieldBricks(GraphBuilder.RHICmdList, Field, It->BrickTableOffset);
	}

	PendingUploads.Empty();

	// Update pools
	if (bBrickTableDirty)
	{
		UploadPool(GraphBuilder.RHICmdList, BrickTableBuffer.GetReference(), BrickTable, TEXT("MaterialCache.HostFieldBrickTable"));
		UploadPool(GraphBuilder.RHICmdList, BrickBlocksBuffer.GetReference(), BrickBlocks, TEXT("MaterialCache.HostFieldBrickBlocks"));
		UploadPool(GraphBuilder.RHICmdList, BrickMomentsBuffer.GetReference(), BrickMoments, TEXT("MaterialCache.HostFieldBrickMoments"));
		UploadPool(GraphBuilder.RHICmdList, OccupancyMipsBuffer.GetReference(), OccupancyMips, TEXT("MaterialCache.HostFieldOccupancyMips"));
		bBrickTableDirty = false;
	}

	// Update entries
	// TODO: Currently all of them, scatter upload instead?
	if (bEntriesDirty && !Entries.IsEmpty())
	{
		const FRHIBufferCreateDesc CreateDesc =
			FRHIBufferCreateDesc::CreateStructured<UE::HLSL::FMaterialCacheFieldEntry>(TEXT("MaterialCache.HostFieldEntryBuffer"), Entries.Num())
				.AddUsage(EBufferUsageFlags::Static)
				.SetInitialState(ERHIAccess::CopySrc)
				.SetInitActionInitializer();

		TRHIBufferInitializer<UE::HLSL::FMaterialCacheFieldEntry> Initializer = GraphBuilder.RHICmdList.CreateBufferInitializer(CreateDesc);
		Initializer.WriteArray(MakeConstArrayView(Entries));
		FBufferRHIRef StagingBufferRHI = Initializer.Finalize();

		GraphBuilder.RHICmdList.CopyBufferRegion(
			EntryBuffer, 0,
			StagingBufferRHI, 0,
			sizeof(UE::HLSL::FMaterialCacheFieldEntry) * Entries.Num()
		);

		bEntriesDirty = false;
	}

	UpdateMemoryStats();
}

void FMaterialCacheFieldProvider::GetDebugVisualizeTagOffsets(TArray<uint32>& OutTagOffsets, int32 TargetFieldIndex)
{
	FScopeLock Lock(&Mutex);

	OutTagOffsets.Reset();

	for (const TPair<FGuid, FResidency>& Pair : Fields)
	{
		if (!Pair.Value.bResident || !Pair.Value.Field.IsValid())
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

FMaterialCacheFieldBindingData FMaterialCacheFieldProvider::GetBindingData()
{
	FScopeLock Lock(&Mutex);

	// Null where nothing is resident; substituting fallbacks is the binder's call, not the owner's
	FMaterialCacheFieldBindingData Out;
	Out.AtlasTexture   = AtlasTexture.GetReference();
	Out.EntryBufferSRV = EntryBufferSRV.GetReference();

	Out.BrickTableSRV    = BrickTableBufferSRV.GetReference();
	Out.BrickBlocksSRV   = BrickBlocksBufferSRV.GetReference();
	Out.BrickMomentsSRV  = BrickMomentsBufferSRV.GetReference();
	Out.OccupancyMipsSRV = OccupancyMipsBufferSRV.GetReference();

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
