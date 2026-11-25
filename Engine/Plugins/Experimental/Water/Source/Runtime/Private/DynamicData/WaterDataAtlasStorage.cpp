// Copyright Epic Games, Inc. All Rights Reserved.

#include "DynamicData/WaterDataAtlasStorage.h"

#include "CoreMinimal.h"
#include "GlobalShader.h"
#include "PipelineStateCache.h"
#include "RenderUtils.h"
#include "RenderCaptureInterface.h"
#include "RenderGraphUtils.h"
#include "RHI.h"
#include "RHIFeatureLevel.h"
#include "RHIStaticStates.h"
#include "RHITextureInitializer.h"
#include "SceneRendering.h"
#include "ShaderParameterStruct.h"
#include "RHIGPUReadback.h"
#include "WaterCommon.h"
#include "WaterModule.h"
#include "WaterViewDataDefinitions.h"

DECLARE_GPU_STAT_NAMED(FWaterDataAtlasStorage_PopulatePagesForView, TEXT("FWaterDataAtlasStorage::PopulatePagesForView"));

// Declared in WaterDataAtlasTypes.h.
DEFINE_STAT(STAT_WaterDisplacementAtlasMemoryMB);
DEFINE_STAT(STAT_WaterDisplacementAtlasResX);
DEFINE_STAT(STAT_WaterDisplacementAtlasResY);
DEFINE_STAT(STAT_WaterDisplacementAtlasPageRes);
DEFINE_STAT(STAT_WaterDisplacementAtlasExtentLOD0);
DEFINE_STAT(STAT_WaterDisplacementAtlasPageExtentLOD0);
DEFINE_STAT(STAT_WaterDisplacementAtlasTexelSizeLOD0);
DEFINE_STAT(STAT_WaterDisplacementAtlasActivePages);
DEFINE_STAT(STAT_WaterDisplacementAtlasUsagePct);
DEFINE_STAT(STAT_WaterDisplacementAtlasZonesWithPages);
DEFINE_STAT(STAT_WaterDisplacementAtlasPagesOutsideLargestZone);
DEFINE_STAT(STAT_WaterNormalsAtlasMemoryMB);
DEFINE_STAT(STAT_WaterNormalsAtlasActivePages);
DEFINE_STAT(STAT_WaterNormalsAtlasUsagePct);
DEFINE_STAT(STAT_WaterNormalsAtlasZonesWithPages);
DEFINE_STAT(STAT_WaterNormalsAtlasPagesOutsideLargestZone);
DEFINE_STAT(STAT_WaterDisplacementNormalsPagesPerRingSide);
DEFINE_STAT(STAT_WaterDisplacementNormalsNumRings);
DEFINE_STAT(STAT_WaterDisplacementNormalsPageExtentRing0);
DEFINE_STAT(STAT_WaterDisplacementNormalsTexelSizeRing0);
DEFINE_STAT(STAT_WaterDisplacementNormalsCoverageRing0);

// GPU resource names for one atlas instance, derived from the desc's Label. Fixed-capacity buffers; derived names truncate at MaxLen.
struct FWaterDataAtlasResourceNames
{
	static constexpr int32 MaxLen = 128;
	TCHAR Label[MaxLen];
	TCHAR Atlas[MaxLen];
	TCHAR AtlasB[MaxLen];
	TCHAR HashTable[MaxLen];
	TCHAR HashTableB[MaxLen];
	TCHAR HashTablePayload[MaxLen];
	TCHAR AtlasPageToSlot[MaxLen];
	TCHAR SlotToAtlasPage[MaxLen];
	TCHAR SlotToAtlasPageB[MaxLen];
	TCHAR Args[MaxLen];
	TCHAR PageCountReadback[MaxLen];
	TCHAR ZonePageCount[MaxLen];
	TCHAR ZonePageList[MaxLen];
	TCHAR ZonePageCountReadback[MaxLen];

	const TCHAR* GetAtlasName(uint32 SetIndex) const { return SetIndex == 0 ? Atlas : AtlasB; }
	const TCHAR* GetHashTableName(uint32 SetIndex) const { return SetIndex == 0 ? HashTable : HashTableB; }
	const TCHAR* GetSlotToAtlasPageName(uint32 SetIndex) const { return SetIndex == 0 ? SlotToAtlasPage : SlotToAtlasPageB; }
};

// Static storage because pooled buffers hold the name pointer while parked in the RDG pool, which can outlast the atlas. Entries dedupe by
// label, so the slab stays at one entry per data type no matter how often atlases are recreated. Render thread only (atlas construction site).
static const FWaterDataAtlasResourceNames& GetWaterDataAtlasResourceNames(const TCHAR* InLabel)
{
	static FWaterDataAtlasResourceNames Entries[8];
	static int32 NumEntries = 0;

	check(IsInRenderingThread());
	for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
	{
		if (FCString::Strcmp(Entries[EntryIndex].Label, InLabel) == 0)
		{
			return Entries[EntryIndex];
		}
	}

	checkf(NumEntries < UE_ARRAY_COUNT(Entries), TEXT("Too many distinct water data atlas labels"));

	FWaterDataAtlasResourceNames& Entry = Entries[NumEntries++];
	FCString::Strncpy(Entry.Label, InLabel, FWaterDataAtlasResourceNames::MaxLen);
	FCString::Snprintf(Entry.Atlas, FWaterDataAtlasResourceNames::MaxLen, TEXT("Water.Atlas.%s"), InLabel);
	FCString::Snprintf(Entry.AtlasB, FWaterDataAtlasResourceNames::MaxLen, TEXT("Water.Atlas.%s.B"), InLabel);
	FCString::Snprintf(Entry.HashTable, FWaterDataAtlasResourceNames::MaxLen, TEXT("Water.PageHashTable.%s"), InLabel);
	FCString::Snprintf(Entry.HashTableB, FWaterDataAtlasResourceNames::MaxLen, TEXT("Water.PageHashTable.%s.B"), InLabel);
	FCString::Snprintf(Entry.HashTablePayload, FWaterDataAtlasResourceNames::MaxLen, TEXT("Water.PageHashTablePayload.%s"), InLabel);
	FCString::Snprintf(Entry.AtlasPageToSlot, FWaterDataAtlasResourceNames::MaxLen, TEXT("Water.AtlasPageToSlot.%s"), InLabel);
	FCString::Snprintf(Entry.SlotToAtlasPage, FWaterDataAtlasResourceNames::MaxLen, TEXT("Water.SlotToAtlasPage.%s"), InLabel);
	FCString::Snprintf(Entry.SlotToAtlasPageB, FWaterDataAtlasResourceNames::MaxLen, TEXT("Water.SlotToAtlasPage.%s.B"), InLabel);
	FCString::Snprintf(Entry.Args, FWaterDataAtlasResourceNames::MaxLen, TEXT("Water.DispatchArgs.%s"), InLabel);
	FCString::Snprintf(Entry.PageCountReadback, FWaterDataAtlasResourceNames::MaxLen, TEXT("Water.PageCountReadback.%s"), InLabel);
	FCString::Snprintf(Entry.ZonePageCount, FWaterDataAtlasResourceNames::MaxLen, TEXT("Water.ZonePageCount.%s"), InLabel);
	FCString::Snprintf(Entry.ZonePageList, FWaterDataAtlasResourceNames::MaxLen, TEXT("Water.ZonePageList.%s"), InLabel);
	FCString::Snprintf(Entry.ZonePageCountReadback, FWaterDataAtlasResourceNames::MaxLen, TEXT("Water.ZonePageCountReadback.%s"), InLabel);

	return Entry;
}

namespace WaterDataAtlasStorage
{
	static bool bTriggerRenderCaptureDisplacement = false;
	static FAutoConsoleVariableRef CVarTriggerRenderCaptureDisplacement(
		TEXT("r.Water.Atlas.Displacement.TriggerRenderCapture"),
		bTriggerRenderCaptureDisplacement,
		TEXT("Trigger a render capture of the displacement atlas passes."),
		ECVF_RenderThreadSafe);

	static bool bTriggerRenderCaptureNormal = false;
	static FAutoConsoleVariableRef CVarTriggerRenderCaptureNormal(
		TEXT("r.Water.Atlas.Normal.TriggerRenderCapture"),
		bTriggerRenderCaptureNormal,
		TEXT("Trigger a render capture of the normals atlas passes."),
		ECVF_RenderThreadSafe);
};

// ---- Shader classes -------------------------------------------------------------------------

// Cull inputs and destination atlas bindings shared by the immediate and deferred page-cull passes.
BEGIN_SHADER_PARAMETER_STRUCT(FWaterPageCullCommonParameters, )
	SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWHashTable)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint4>, OutHashTablePayload)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, OutAtlasArgs)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, OutSlotToAtlasPage)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, OutAtlasPageToSlot)
	SHADER_PARAMETER(uint32, HashTableSize)
	SHADER_PARAMETER(uint32, InAtlasPageCapacity)
	SHADER_PARAMETER(uint32, InOwnerViewKey)
	SHADER_PARAMETER(uint32, InOwnerViewIndex)
	SHADER_PARAMETER(uint32, InNumZones)
	SHADER_PARAMETER_ARRAY(FUintVector4, InZoneIndices, [WATER_MAX_ZONES])
	SHADER_PARAMETER_ARRAY(FVector4f, InZoneBoundsTranslatedXY, [WATER_MAX_ZONES])
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, OutZonePageCount)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, OutZonePageList)
	SHADER_PARAMETER(uint32, InZonePageListStride)
	SHADER_PARAMETER(float, InPageExtentLOD0)
	SHADER_PARAMETER_STRUCT_INCLUDE(FWaterLadderGridAnchorParameters, LadderGridAnchors)
END_SHADER_PARAMETER_STRUCT()

class FWaterPageCullCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FWaterPageCullCS);
	SHADER_USE_PARAMETER_STRUCT(FWaterPageCullCS, FGlobalShader);

	// Atlas rendering is not integrated yet; do not compile these shaders for existing projects.
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters) { return false; }

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FWaterPageCullCommonParameters, Common)
		SHADER_PARAMETER(uint32, InMaxTheoreticalPageCount)
		SHADER_PARAMETER_ARRAY(FVector4f, InZoneBoundsZViewRelative, [WATER_MAX_ZONES])
		SHADER_PARAMETER(float, InMaxHorizontalDisplacement)
	END_SHADER_PARAMETER_STRUCT()

};
IMPLEMENT_GLOBAL_SHADER(FWaterPageCullCS, "/Plugin/Water/Private/DynamicData/WaterPageCull.usf", "MainCS", SF_Compute);

// Deferred tight normals-page cull. Inserts into the normals atlas's hash table (the RWHashTable UAV set) while sampling the shape atlas through its own read-only bindings.
class FWaterPageCullDeferredCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FWaterPageCullDeferredCS);
	SHADER_USE_PARAMETER_STRUCT(FWaterPageCullDeferredCS, FGlobalShader);

	// Atlas rendering is not integrated yet; do not compile these shaders for existing projects.
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters) { return false; }

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FWaterPageCullCommonParameters, Common)
		SHADER_PARAMETER(uint32, InPageResTotal)
		SHADER_PARAMETER(uint32, InShapeAtlasNumRows)
		SHADER_PARAMETER(uint32, InShapeHashTableSize)
		SHADER_PARAMETER(uint32, InShapeOwnerViewIndex)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, InShapeHashTable)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, InShapeSlotToAtlasPage)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, InShapeZonePageCount)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D<float4>, InShapeAtlas)
		SHADER_PARAMETER_SAMPLER(SamplerState, InShapeAtlasSampler)
		SHADER_PARAMETER(float, InNormalsAnchorExtent)
		SHADER_PARAMETER(uint32, InNormalsClipmapRes)
		SHADER_PARAMETER(uint32, InNormalsTheoreticalPageCount)
		SHADER_PARAMETER_ARRAY(FVector4f, InNormalsLadderGridAnchors, [WATER_MAX_ANCHOR_LODS])
		SHADER_PARAMETER_TEXTURE(Texture2DArray<float4>, InWaterInfoTexture)
		SHADER_PARAMETER(FVector2f, InWaterInfoTextureSize)
		SHADER_PARAMETER_ARRAY(FVector4f, InWaterInfoAABBsViewRelative, [WATER_INFO_MAX_SLICES])
		SHADER_PARAMETER(uint32, InWaterInfoNumSlices)
		SHADER_PARAMETER(FVector2f, InWaterInfoHeightExtentViewRelative)
	END_SHADER_PARAMETER_STRUCT()

};
IMPLEMENT_GLOBAL_SHADER(FWaterPageCullDeferredCS, "/Plugin/Water/Private/DynamicData/WaterPageCullDeferred.usf", "MainCS", SF_Compute);

class FWaterPageHashTableClearCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FWaterPageHashTableClearCS);
	SHADER_USE_PARAMETER_STRUCT(FWaterPageHashTableClearCS, FGlobalShader);

	// Atlas rendering is not integrated yet; do not compile these shaders for existing projects.
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters) { return false; }

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(uint32, InHashTableSize)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, OutHashTable)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, OutSlotToAtlasPage)
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FWaterPageHashTableClearCS, "/Plugin/Water/Private/DynamicData/WaterPageHashTableClear.usf", "MainCS", SF_Compute);

// Compute shader that inserts tiles for a set of translated-world positions (each tagged with a water zone) into the hash table.
// One thread per position; idempotent (already-present tiles are skipped).
class FWaterPopulatePagesForPositionsCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FWaterPopulatePagesForPositionsCS);
	SHADER_USE_PARAMETER_STRUCT(FWaterPopulatePagesForPositionsCS, FGlobalShader);

	// Atlas rendering is not integrated yet; do not compile these shaders for existing projects.
	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters) { return false; }

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(uint32, InOwnerViewKey)
		SHADER_PARAMETER(uint32, InOwnerViewIndex)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float4>, InPositions)
		SHADER_PARAMETER(uint32, InNumPositions)
		SHADER_PARAMETER(float, InPageExtentLOD0)
		SHADER_PARAMETER_STRUCT_INCLUDE(FWaterLadderGridAnchorParameters, LadderGridAnchors)
		SHADER_PARAMETER(uint32, InAtlasPageCapacity)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint32>, OutAtlasArgs)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint32>, RWHashTable)
		SHADER_PARAMETER(uint32, HashTableSize)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint4>, OutHashTablePayload)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint32>, OutSlotToAtlasPage)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint32>, OutAtlasPageToSlot)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint32>, OutZonePageCount)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint32>, OutZonePageList)
		SHADER_PARAMETER(uint32, InZonePageListStride)
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FWaterPopulatePagesForPositionsCS, "/Plugin/Water/Private/DynamicData/WaterPopulatePagesForPositions.usf", "MainCS", SF_Compute);

// ---- FWaterDataAtlasStorage -------------------------------------------------------

// Fills the cull inputs and destination atlas bindings shared by both page-cull passes.
// InLadderData supplies the snapshotted anchors used for page addressing. InZones fill the zone slots in order.
static void SetPageCullCommonParameters(
	FWaterPageCullCommonParameters& OutCommon,
	FRDGBuilder& InGraphBuilder,
	const FWaterDataAtlasData& InAtlasData,
	const FSceneView& InView,
	TConstArrayView<FWaterZoneCullBounds> InZones,
	const FWaterDataAtlasData& InLadderData)
{
	OutCommon.InOwnerViewKey = InView.GetViewKey();
	OutCommon.InOwnerViewIndex = InAtlasData.ViewIndices->Add(OutCommon.InOwnerViewKey);
	ensureMsgf(OutCommon.InOwnerViewIndex < WATER_PAGE_KEY_MAX_VIEWS, TEXT("Water atlas writer capacity exceeded"));
	OutCommon.View = GetShaderBinding(InView.ViewUniformBuffer);
	check(OutCommon.View);
	OutCommon.RWHashTable = InAtlasData.HashTableUAV;
	OutCommon.OutHashTablePayload = InAtlasData.HashTablePayloadUAV;
	OutCommon.OutAtlasArgs = InGraphBuilder.CreateUAV(FRDGBufferUAVDesc(InAtlasData.ArgsBuffer, PF_R32_UINT));
	OutCommon.OutSlotToAtlasPage = InAtlasData.SlotToAtlasPageUAV;
	OutCommon.OutAtlasPageToSlot = InAtlasData.AtlasPageToSlotUAV;
	OutCommon.HashTableSize = InAtlasData.GetHashTableSize();
	OutCommon.InAtlasPageCapacity = InAtlasData.AtlasPageCapacity;

	const FVector3d PreViewTranslation = InView.ViewMatrices.GetPreViewTranslation();

	check(InZones.Num() <= WATER_MAX_ZONES);
	OutCommon.InNumZones = (uint32)InZones.Num();

	for (int32 ZoneSlot = 0; ZoneSlot < WATER_MAX_ZONES; ++ZoneSlot)
	{
		const FWaterZoneCullBounds* Zone = InZones.IsValidIndex(ZoneSlot) ? &InZones[ZoneSlot] : nullptr;
		const FBox Bounds = Zone ? Zone->Bounds : FBox(ForceInit);

		OutCommon.InZoneIndices[ZoneSlot] = FUintVector4(Zone ? (uint32)Zone->ZoneIndex : 0u, 0u, 0u, 0u);

		OutCommon.InZoneBoundsTranslatedXY[ZoneSlot] = Bounds.IsValid
			? FVector4f((float)(Bounds.Min.X + PreViewTranslation.X), (float)(Bounds.Min.Y + PreViewTranslation.Y), (float)(Bounds.Max.X + PreViewTranslation.X), (float)(Bounds.Max.Y + PreViewTranslation.Y))
			: FVector4f(TNumericLimits<float>::Max(), TNumericLimits<float>::Max(), -TNumericLimits<float>::Max(), -TNumericLimits<float>::Max());
	}

	OutCommon.OutZonePageCount = InAtlasData.ZonePageCountUAV;
	OutCommon.OutZonePageList = InAtlasData.ZonePageListUAV;
	OutCommon.InZonePageListStride = InAtlasData.GetZonePageListStride();
	// Allocation must use the same anchors as generation and sampling; ViewOrigin need not equal -PreViewTranslation.
	OutCommon.InPageExtentLOD0 = InLadderData.Ladder.AnchorPageExtent;

	SetWaterLadderGridAnchorParameters(OutCommon.LadderGridAnchors, InLadderData.LadderGridAnchors);
}

FWaterDataAtlasStorage::FWaterDataAtlasStorage(const FWaterDataAtlasDesc& InDesc)
	: Desc(InDesc)
	, Names(GetWaterDataAtlasResourceNames(InDesc.Label))
{
}

void FWaterDataAtlasStorage::Initialize_RenderThread(const FAllocationParams& InParams)
{
	check(IsInRenderingThread());

	if (!ensureMsgf(WaterAtlasLayout::IsAtlasFormatSupported(InParams.Format), TEXT("Unsupported water atlas format: %d"), int32(InParams.Format)))
	{
		return;
	}

	check(InParams.PageResTotal % WATER_ATLAS_BLOCK_SIZE == 0);

	// Compare geometry settings before replacing the snapshot to avoid repeating warnings on camera-driven reallocations.
	if (Desc.PageKind == EWaterPageKind::Shape && InParams.MinShapeTexelSize > 0.0f
		&& (InParams.MinShapeTexelSize != AllocatedParams_RT.MinShapeTexelSize || InParams.LOD0Distance != AllocatedParams_RT.LOD0Distance || InParams.PageResTotal != AllocatedParams_RT.PageResTotal))
	{
		const float FinestRingRadius = (WATER_SHAPE_PAGES_PER_RING_SIDE / 2.0f) * WaterAtlasLayout::GetMinShapePageExtent(InParams.PageResTotal, InParams.MinShapeTexelSize);

		if (InParams.LOD0Distance > FinestRingRadius)
		{
			UE_LOGF(LogWater, Warning, "Water %ls atlas page resolution %u cannot match the requested geometry density through LOD0 distance %.1f cm (finest-ring radius %.1f cm). Reduce water mesh tessellation or LOD scale.",
				Desc.Label, InParams.PageResTotal, InParams.LOD0Distance, FinestRingRadius);
		}
	}

	AllocatedParams_RT = InParams;
	AllocatedParams_RT.TanHalfFovH = FMath::Max(InParams.TanHalfFovH, 0.01f);
	// Rings clamp to the hard max (the clipmap packs LOD in 4 bits). Buffers and the atlas texture are
	// sized once here; everything downstream clamps the active region to this.
	AllocatedParams_RT.LadderReservation.NumRings = FMath::Clamp(InParams.LadderReservation.NumRings, 1u, WaterAtlasLayout::MaxLODCount);
	AllocatedParams_RT.ZoneOverlapScale = FMath::Max(InParams.ZoneOverlapScale, 1.0f);
	// At least one view's worth, so a zero/undersized request cannot produce an unusable pool.
	AllocatedParams_RT.PageCapacity = FMath::Max(InParams.PageCapacity, WaterAtlasLayout::ComputeActivePageCapacity(AllocatedParams_RT.LadderReservation, AllocatedParams_RT.TanHalfFovH));

	// The atlas texture is PageCapacity/WATER_ATLAS_WIDTH_PAGES rows of PageResTotal texels; capacity beyond the hardware ceiling would fail texture creation, so clamp and degrade to page drop.
	// Normals generation also allocates a displacement page with a derivative halo.
	const uint32 MaxPageRes = Desc.PageKind == EWaterPageKind::Normals
		? FMath::Max(AllocatedParams_RT.PageResTotal, uint32(WATER_NORMALS_DISPLACEMENT_PAGE_RES)) : AllocatedParams_RT.PageResTotal;
	const uint32 MaxAtlasRows = FMath::Max(1u, GetMax2DTextureDimension() / FMath::Max(1u, MaxPageRes));
	const uint32 MaxPageCapacity = MaxAtlasRows * WATER_ATLAS_WIDTH_PAGES;

	if (AllocatedParams_RT.PageCapacity > MaxPageCapacity)
	{
		UE_LOGF(LogWater, Warning, "Water %ls atlas page capacity %u clamped to %u by the max 2D texture dimension (%u).", Desc.Label, AllocatedParams_RT.PageCapacity, MaxPageCapacity, GetMax2DTextureDimension());

		AllocatedParams_RT.PageCapacity = MaxPageCapacity;
	}

	AllocatedParams_RT.PageCapacity = WaterAtlasLayout::RoundUpToAtlasRows(AllocatedParams_RT.PageCapacity);

	const uint32 AllocatedPageCapacity = AllocatedParams_RT.PageCapacity;
	const uint32 AtlasRowsPages = AllocatedPageCapacity / WATER_ATLAS_WIDTH_PAGES;

	UE_LOGF(LogWater, Verbose, "Water %ls atlas Initialize: PageResTotal=%u (texels=%u+%u gutter), Rings=%u, TanHalfFovH=%.3f, AtlasRes=%ux%u, pages=%u",
		Desc.Label, InParams.PageResTotal, InParams.PageResTotal - InParams.GutterTexels, InParams.GutterTexels,
		AllocatedParams_RT.LadderReservation.NumRings, AllocatedParams_RT.TanHalfFovH,
		InParams.PageResTotal * GetAtlasWidthPages(), InParams.PageResTotal * AtlasRowsPages, AllocatedPageCapacity);

	const int32 AtlasResolutionX = (int32)(AllocatedParams_RT.PageResTotal * GetAtlasWidthPages());
	const int32 AtlasResolutionY = (int32)(AllocatedParams_RT.PageResTotal * AtlasRowsPages);
	const uint32 AllocatedHashTableSize = WaterAtlasLayout::ComputeActiveHashTableSize(AllocatedPageCapacity);

	FRHICommandListImmediate& RHICmdList = FRHICommandListExecutor::GetImmediateCommandList();

	// Create fallback SRVs once — survive Deinitialize_RenderThread() so view binding always has valid (zero) resources.
	if (!FallbackAtlasSRV)
	{
		// 1x1 PF_FloatRGBA fallback atlas — shaders see zero data when the atlas is disabled.
		const FRHITextureCreateDesc FallbackAtlasDesc = FRHITextureCreateDesc::Create2D(
			TEXT("WaterDataAtlas.FallbackAtlas"), 1, 1, PF_FloatRGBA)
			.SetFlags(ETextureCreateFlags::ShaderResource)
			.SetInitActionInitializer();

		FRHITextureInitializer FallbackAtlasInitializer = RHICmdList.CreateTextureInitializer(FallbackAtlasDesc);

		const uint64 ZeroTexel = 0;
		FallbackAtlasInitializer.GetTexture2DSubresource(0).WriteData(&ZeroTexel, sizeof(ZeroTexel));
		FallbackAtlasTexture = FallbackAtlasInitializer.Finalize();
		FallbackAtlasSRV = RHICmdList.CreateShaderResourceView(FallbackAtlasTexture, FRHIViewDesc::CreateTextureSRV().SetMipRange(0, 1).SetDimensionFromTexture(FallbackAtlasTexture));

		// Pooled allocations recycle memory: zero each single entry so the empty-key sentinel holds and lookups cannot report a false hit.
		FallbackHashTablePooled = AllocatePooledBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), 1), TEXT("WaterDataAtlas.FallbackHashTable"));
		void* FallbackHashTableData = RHICmdList.LockBuffer(FallbackHashTablePooled->GetRHI(), 0, sizeof(uint32), RLM_WriteOnly);
		FMemory::Memzero(FallbackHashTableData, sizeof(uint32));
		RHICmdList.UnlockBuffer(FallbackHashTablePooled->GetRHI());
		FallbackHashTableSRV = RHICmdList.CreateShaderResourceView(FallbackHashTablePooled->GetRHI(), FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(PF_R32_UINT));

		FallbackSlotToAtlasPagePooled = AllocatePooledBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), 1), TEXT("WaterDataAtlas.FallbackSlotToAtlasPage"));
		void* FallbackSlotToAtlasPageData = RHICmdList.LockBuffer(FallbackSlotToAtlasPagePooled->GetRHI(), 0, sizeof(uint32), RLM_WriteOnly);
		FMemory::Memzero(FallbackSlotToAtlasPageData, sizeof(uint32));
		RHICmdList.UnlockBuffer(FallbackSlotToAtlasPagePooled->GetRHI());
		FallbackSlotToAtlasPageSRV = RHICmdList.CreateShaderResourceView(FallbackSlotToAtlasPagePooled->GetRHI(), FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(PF_R32_UINT));
	}

	// Keep zero fallback resources available when the requested atlas dimensions are unsupported.
	const uint64 RequiredAtlasWidth = uint64(MaxPageRes) * GetAtlasWidthPages();
	if (!ensureMsgf(RequiredAtlasWidth <= GetMax2DTextureDimension(), TEXT("Water %s atlas width %llu exceeds the maximum 2D texture dimension (%u)."), Desc.Label, RequiredAtlasWidth, GetMax2DTextureDimension()))
	{
		Deinitialize_RenderThread();
		return;
	}

	AtlasFormat = AllocatedParams_RT.Format;
	NumAllocatedSets_RT = AllocatedParams_RT.bDoubleBuffer ? 2u : 1u;
	CurrentSetIndex_RT = 0;
	++AllocationEpoch_RT;

	for (uint32 SetIndex = 0; SetIndex < 2u; ++SetIndex)
	{
		if (SetIndex >= NumAllocatedSets_RT)
		{
			AtlasTextures[SetIndex] = nullptr;
			AtlasSRVs[SetIndex] = nullptr;
			PageHashTablesPooled[SetIndex] = nullptr;
			PageHashTableSRVs[SetIndex] = nullptr;
			SlotToAtlasPagesPooled[SetIndex] = nullptr;
			SlotToAtlasPageSRVs[SetIndex] = nullptr;
			continue;
		}

		const FRHITextureCreateDesc AtlasDesc = FRHITextureCreateDesc::Create2D(Names.GetAtlasName(SetIndex), AtlasResolutionX, AtlasResolutionY, AllocatedParams_RT.Format) .SetFlags(ETextureCreateFlags::ShaderResource | ETextureCreateFlags::UAV);

		FTextureRHIRef Atlas = RHICmdList.CreateTexture(AtlasDesc);
		AtlasTextures[SetIndex] = Atlas;
		AtlasSRVs[SetIndex] = RHICmdList.CreateShaderResourceView(Atlas, FRHIViewDesc::CreateTextureSRV().SetMipRange(0, 1).SetDimensionFromTexture(Atlas));

		// Hash page table: one uint slot per atlas page; cleared to 0 (empty sentinel) each frame.
		{
			PageHashTablesPooled[SetIndex] = AllocatePooledBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), AllocatedHashTableSize), Names.GetHashTableName(SetIndex));
			PageHashTableSRVs[SetIndex] = RHICmdList.CreateShaderResourceView(PageHashTablesPooled[SetIndex]->GetRHI(), FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(PF_R32_UINT));
		}

		// SlotToAtlasPage: hash slot -> atlas page index, written atomically by the cull pass.
		{
			SlotToAtlasPagesPooled[SetIndex] = AllocatePooledBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), AllocatedHashTableSize), Names.GetSlotToAtlasPageName(SetIndex));
			SlotToAtlasPageSRVs[SetIndex] = RHICmdList.CreateShaderResourceView(SlotToAtlasPagesPooled[SetIndex]->GetRHI(), FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(PF_R32_UINT));
		}
	}

	// Per-slot tile coordinates, LOD, zone, page kind and persistent writer key for generation and debug readback.
	{
		PageHashTablePayloadPooled = AllocatePooledBuffer(FRDGBufferDesc::CreateStructuredDesc(4 * sizeof(uint32), AllocatedHashTableSize), Names.HashTablePayload);
	}

	// AtlasPageToSlot: atlas page index -> hash slot, written atomically by the cull pass.
	{
		AtlasPageToSlotPooled = AllocatePooledBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), AllocatedPageCapacity), Names.AtlasPageToSlot);
	}
}

void FWaterDataAtlasStorage::Deinitialize_RenderThread()
{
	check(IsInRenderingThread());

	AllocatedParams_RT = FAllocationParams();

	// Free main resources. Fallback SRVs remain alive for view binding.
	for (uint32 SetIndex = 0; SetIndex < 2u; ++SetIndex)
	{
		AtlasTextures[SetIndex] = nullptr;
		AtlasSRVs[SetIndex] = nullptr;
		PageHashTablesPooled[SetIndex] = nullptr;
		PageHashTableSRVs[SetIndex] = nullptr;
		SlotToAtlasPagesPooled[SetIndex] = nullptr;
		SlotToAtlasPageSRVs[SetIndex] = nullptr;
	}

	PageHashTablePayloadPooled = nullptr;
	AtlasPageToSlotPooled = nullptr;
	NumAllocatedSets_RT = 1;
	CurrentSetIndex_RT = 0;
	++AllocationEpoch_RT;
}

uint32 FWaterDataAtlasStorage::GetAtlasWidthPages() const
{
	return WATER_ATLAS_WIDTH_PAGES;
}

uint32 FWaterDataAtlasStorage::GetAtlasHeightPages() const
{
	return AllocatedParams_RT.PageCapacity / WATER_ATLAS_WIDTH_PAGES;
}

WaterAtlasLayout::FLadderConfig FWaterDataAtlasStorage::ComputeViewLadder(double ObserverZ, double WaterZ, float ScreenWidth, float TanHalfFovH, const WaterAtlasLayout::FWaterAtlasSettings& InSettings) const
{
	using namespace WaterAtlasLayout;

	FLadderContext Context;
	Context.ObserverZ = ObserverZ;
	Context.WaterLevelZ = WaterZ;
	Context.ScreenWidth = ScreenWidth;
	Context.TanHalfFovH = TanHalfFovH;
	Context.PageResTotal = AllocatedParams_RT.PageResTotal;
	Context.MinShapeTexelSize = AllocatedParams_RT.MinShapeTexelSize;
	Context.LOD0Distance = AllocatedParams_RT.LOD0Distance;
	Context.GeometryMaxLOD = AllocatedParams_RT.GeometryMaxLOD;
	Context.Settings = InSettings;

	FLadderConfig Ladder = Desc.ComputeLadder(Context);
	if (!Ladder.IsEnabled() || !AllocatedParams_RT.LadderReservation.IsEnabled())
	{
		return FLadderConfig();
	}

	// Clamp elementwise to the reservation. The anchor clamp is per policy: a demand-driven anchor
	// (normals) must not go finer than reserved (more rings/pages than were allocated), while an exact
	// anchor (shape) must track its ladder at any altitude and only clamps its ring count.
	if (Desc.bClampAnchorToReservation)
	{
		Ladder.AnchorPageExtent = FMath::Max(Ladder.AnchorPageExtent, AllocatedParams_RT.LadderReservation.AnchorPageExtent);
	}

	Ladder.ClipmapRes = FMath::Min(Ladder.ClipmapRes, AllocatedParams_RT.LadderReservation.ClipmapRes);
	Ladder.NumRings = FMath::Min(Ladder.NumRings, AllocatedParams_RT.LadderReservation.NumRings);

	return Ladder;
}

void FWaterDataAtlasStorage::SetStats(const FWaterDataAtlasData& Data) const
{
	const uint32 AtlasResX = Data.PageResTotal * WATER_ATLAS_WIDTH_PAGES;
	const uint32 AtlasResY = Data.PageResTotal * GetAtlasHeightPages();
	const uint32 BytesPerTexel = GPixelFormats[AtlasFormat].BlockBytes;

	if (Desc.Stats == EWaterDataAtlasStats::Displacement)
	{
		SET_DWORD_STAT(STAT_WaterDisplacementAtlasPageRes, Data.PageResTotal);
		SET_FLOAT_STAT(STAT_WaterDisplacementAtlasTexelSizeLOD0, Data.GetTexelSizeLOD0());
		SET_FLOAT_STAT(STAT_WaterDisplacementAtlasPageExtentLOD0, Data.Ladder.AnchorPageExtent / 100.0f);
		// Ring 0 coverage diameter: ClipmapRes pages per side centered on the observer.
		SET_FLOAT_STAT(STAT_WaterDisplacementAtlasExtentLOD0, Data.Ladder.ClipmapRes * Data.Ladder.AnchorPageExtent / 100.0f);
		SET_FLOAT_STAT(STAT_WaterDisplacementAtlasMemoryMB, (AtlasResX * AtlasResY * BytesPerTexel) / (1024.0f * 1024.0f));
		SET_DWORD_STAT(STAT_WaterDisplacementAtlasResX, AtlasResX);
		SET_DWORD_STAT(STAT_WaterDisplacementAtlasResY, AtlasResY);
	}
	else
	{
		// Normals ladder insight; zeros whenever the ladder is disabled this frame.
		SET_DWORD_STAT(STAT_WaterDisplacementNormalsPagesPerRingSide, Data.Ladder.ClipmapRes);
		SET_DWORD_STAT(STAT_WaterDisplacementNormalsNumRings, Data.Ladder.NumRings);
		SET_FLOAT_STAT(STAT_WaterDisplacementNormalsPageExtentRing0, Data.Ladder.AnchorPageExtent / 100.0f);
		SET_FLOAT_STAT(STAT_WaterDisplacementNormalsTexelSizeRing0, Data.GetTexelSizeLOD0());
		SET_FLOAT_STAT(STAT_WaterDisplacementNormalsCoverageRing0, Data.Ladder.ClipmapRes * Data.Ladder.AnchorPageExtent / 100.0f);
		SET_FLOAT_STAT(STAT_WaterNormalsAtlasMemoryMB, (AtlasResX * AtlasResY * BytesPerTexel) / (1024.0f * 1024.0f));
	}
}

FWaterDataAtlasRDGSRVs FWaterDataAtlasStorage::GetRDGSRVs_RenderThread(FRDGBuilder& GraphBuilder) const
{
	FWaterDataAtlasRDGSRVs Result;

	if (!IsAllocated())
	{
		return Result;
	}

	const uint32 SetIndex = CurrentSetIndex_RT;
	FRDGTextureRef Texture = RegisterExternalTexture(GraphBuilder, AtlasTextures[SetIndex], Names.GetAtlasName(SetIndex));
	FRDGBufferRef HashTable = GraphBuilder.RegisterExternalBuffer(PageHashTablesPooled[SetIndex], Names.GetHashTableName(SetIndex));
	FRDGBufferRef SlotToAtlasPage = GraphBuilder.RegisterExternalBuffer(SlotToAtlasPagesPooled[SetIndex], Names.GetSlotToAtlasPageName(SetIndex));
	Result.AtlasSRV = GraphBuilder.CreateSRV(Texture);
	Result.HashTableSRV = GraphBuilder.CreateSRV(HashTable, PF_R32_UINT);
	Result.SlotToAtlasPageSRV = GraphBuilder.CreateSRV(SlotToAtlasPage, PF_R32_UINT);

	// The set becomes raw, read-only history after the next frame's flip.
	GraphBuilder.SetTextureAccessFinal(Texture, ERHIAccess::SRVMask);
	GraphBuilder.SetBufferAccessFinal(HashTable, ERHIAccess::SRVMask);
	GraphBuilder.SetBufferAccessFinal(SlotToAtlasPage, ERHIAccess::SRVMask);

	return Result;
}

FWaterDataAtlasData FWaterDataAtlasStorage::GetData(FRDGBuilder& InGraphBuilder, const FSceneView& InView, double WaterZ, TConstArrayView<FWaterAtlasViewParams> ViewParams, const WaterAtlasLayout::FWaterAtlasSettings& InSettings)
{
	using namespace WaterAtlasLayout;

	FWaterDataAtlasData Data;
	Data.OwnerViewKey = InView.GetViewKey();
	Data.ViewIndices->Add(Data.OwnerViewKey);
	Data.ObserverPositionWorldSpace = -InView.ViewMatrices.GetPreViewTranslation();
	Data.PageResTotal = AllocatedParams_RT.PageResTotal;
	Data.UsableRes = AllocatedParams_RT.PageResTotal - AllocatedParams_RT.GutterTexels;

	// Dispatch-args entry: page-pool counter in [0], then the fixed per-page group count.
	// BUF_SourceCopy: the page count is later read back to the CPU via a GPU copy.
	const uint32 PageGroupsX = Data.PageResTotal / WATER_ATLAS_BLOCK_SIZE;
	FRDGBufferDesc ArgsDesc = FRDGBufferDesc::CreateIndirectDesc(sizeof(uint32), 3);
	ArgsDesc.Usage |= BUF_SourceCopy;
	Data.ArgsBuffer = InGraphBuilder.CreateBuffer(ArgsDesc, Names.Args);
	TStaticArray<uint32, 3> DispatchArgs = { 0, PageGroupsX * PageGroupsX, 1 };
	InGraphBuilder.QueueBufferUpload(Data.ArgsBuffer, MakeArrayView(DispatchArgs));

	// Per-frame ladder from the primary view, clamped to the allocation-time reservation.
	const float FovM00 = InView.ViewMatrices.GetViewToClip().M[0][0];
	const float TanHalfFovH = (FovM00 > 0.0f) ? (1.0f / FovM00) : 1.0f;
	Data.Ladder = ComputeViewLadder(InView.ViewMatrices.GetViewOrigin().Z, WaterZ, (float)InView.UnscaledViewRect.Size().X, TanHalfFovH, InSettings);

	Data.PreViewTranslation = InView.ViewMatrices.GetPreViewTranslation();
	Data.LadderGridAnchors = ComputeWaterLadderGridAnchors(FVector2d(Data.ObserverPositionWorldSpace.X, Data.ObserverPositionWorldSpace.Y), Data.PreViewTranslation, Data.Ladder);

	Data.AtlasNumCols = GetAtlasWidthPages();
	Data.AtlasNumRows = GetAtlasHeightPages(); // static max — actual texture height, used for UV normalization

	// All views share one atlas: active capacity = the sum of per-view demand, clamped to the allocated
	// ceiling (which is itself summed over the persistent observers, so the clamp only absorbs transient overshoot).
	const uint32 AllocatedPageCapacity = AllocatedParams_RT.PageCapacity;
	uint32 SummedPageCapacity = 0;
	for (const FWaterAtlasViewParams& VP : ViewParams)
	{
		const FLadderConfig ViewLadder = ComputeViewLadder(VP.ObserverZ, VP.WaterLevelZAtView, VP.ScreenWidth, VP.TanHalfFovH, InSettings);
		SummedPageCapacity += ComputeActivePageCapacity(ViewLadder, VP.TanHalfFovH);
	}
	// Fall back to the primary-view estimate when no per-view params were provided.
	if (SummedPageCapacity == 0)
	{
		SummedPageCapacity = ComputeActivePageCapacity(Data.Ladder, AllocatedParams_RT.TanHalfFovH);
	}

	// Overlapping zones each hold their own pages for a shared tile; keep the allocation-time headroom in the active pool.
	SummedPageCapacity = WaterAtlasLayout::RoundUpToAtlasRows((uint32)FMath::CeilToInt((float)SummedPageCapacity * AllocatedParams_RT.ZoneOverlapScale));
	Data.AtlasPageCapacity = FMath::Min(SummedPageCapacity, AllocatedPageCapacity);

	SetStats(Data);

	Data.AllocationEpoch = AllocationEpoch_RT;

	const uint32 SetIndex = CurrentSetIndex_RT;
	check(AtlasTextures[SetIndex]);

	Data.AtlasRDGTexture = InGraphBuilder.RegisterExternalTexture(CreateRenderTarget(AtlasTextures[SetIndex], Names.GetAtlasName(SetIndex)));
	Data.AtlasRDGTextureUAV = InGraphBuilder.CreateUAV(FRDGTextureUAVDesc(Data.AtlasRDGTexture, 0));

	Data.HashTableBuffer = InGraphBuilder.RegisterExternalBuffer(PageHashTablesPooled[SetIndex], Names.GetHashTableName(SetIndex));
	Data.HashTableUAV = InGraphBuilder.CreateUAV(FRDGBufferUAVDesc(Data.HashTableBuffer, PF_R32_UINT));

	Data.HashTablePayloadBuffer = InGraphBuilder.RegisterExternalBuffer(PageHashTablePayloadPooled, Names.HashTablePayload);
	Data.HashTablePayloadUAV = InGraphBuilder.CreateUAV(FRDGBufferUAVDesc(Data.HashTablePayloadBuffer));

	Data.AtlasPageToSlotBuffer = InGraphBuilder.RegisterExternalBuffer(AtlasPageToSlotPooled, Names.AtlasPageToSlot);
	Data.AtlasPageToSlotUAV = InGraphBuilder.CreateUAV(FRDGBufferUAVDesc(Data.AtlasPageToSlotBuffer, PF_R32_UINT));

	Data.SlotToAtlasPageBuffer = InGraphBuilder.RegisterExternalBuffer(SlotToAtlasPagesPooled[SetIndex], Names.GetSlotToAtlasPageName(SetIndex));
	Data.SlotToAtlasPageUAV = InGraphBuilder.CreateUAV(FRDGBufferUAVDesc(Data.SlotToAtlasPageBuffer, PF_R32_UINT));
	Data.SlotToAtlasPageSRV = InGraphBuilder.CreateSRV(FRDGBufferSRVDesc(Data.SlotToAtlasPageBuffer, PF_R32_UINT));

	// Per-zone page counters and lists. Transient: rebuilt by this frame's insertions. BUF_SourceCopy: the counters are read back for stats.
	{
		FRDGBufferDesc ZoneCountDesc = FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), WATER_MAX_ZONES);
		ZoneCountDesc.Usage |= BUF_SourceCopy;
		Data.ZonePageCountBuffer = InGraphBuilder.CreateBuffer(ZoneCountDesc, Names.ZonePageCount);
		Data.ZonePageCountUAV = InGraphBuilder.CreateUAV(FRDGBufferUAVDesc(Data.ZonePageCountBuffer, PF_R32_UINT));
		AddClearUAVPass(InGraphBuilder, Data.ZonePageCountUAV, 0u);

		Data.ZonePageListBuffer = InGraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), FMath::Max(1u, WATER_MAX_ZONES * Data.GetZonePageListStride())), Names.ZonePageList);
		Data.ZonePageListUAV = InGraphBuilder.CreateUAV(FRDGBufferUAVDesc(Data.ZonePageListBuffer, PF_R32_UINT));
		// The list is only written by insertion passes, which do not run every frame: the deferred normals cull is skipped for
		// zones whose water info is not ready (e.g. the first frames after a map opens), yet the per-zone input cull still binds
		// the list. Readers never go past the zone's counter (0 in that case), but RDG requires the resource to be produced
		// before it is read. Clearing it here satisfies that; WATER_MAX_ZONES * capacity uints, negligible.
		AddClearUAVPass(InGraphBuilder, Data.ZonePageListUAV, 0u);
	}

	// Clear all hash table slots once per frame here, so that all views' page cull passes can accumulate
	// into a single hash table without clobbering each other.
	{
		const uint32 ActiveHashTableSize = Data.GetHashTableSize();
		FWaterPageHashTableClearCS::FParameters* PassParameters = InGraphBuilder.AllocParameters<FWaterPageHashTableClearCS::FParameters>();
		PassParameters->InHashTableSize = ActiveHashTableSize;
		PassParameters->OutHashTable = Data.HashTableUAV;
		PassParameters->OutSlotToAtlasPage = Data.SlotToAtlasPageUAV;

		TShaderMapRef<FWaterPageHashTableClearCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
		FComputeShaderUtils::AddPass(InGraphBuilder, RDG_EVENT_NAME("WaterPageHashTableClear(%s)", Desc.Label), ComputeShader, PassParameters,FComputeShaderUtils::GetGroupCount(ActiveHashTableSize, 64));
	}

	return Data;
}

FWaterDataAtlasData FWaterDataAtlasStorage::Init_RenderThread(FRDGBuilder& InGraphBuilder, const FSceneView& InView, double WaterZ, TConstArrayView<FWaterAtlasViewParams> ViewParams, const WaterAtlasLayout::FWaterAtlasSettings& InSettings)
{
	return GetData(InGraphBuilder, InView, WaterZ, ViewParams, InSettings);
}

void FWaterDataAtlasStorage::PopulatePagesForView_RenderThread(FRDGBuilder& InGraphBuilder, const FWaterDataAtlasData& InAtlasData, const FSceneView& InView, TConstArrayView<FWaterZoneCullBounds> InZones)
{
	RDG_EVENT_SCOPE_STAT(InGraphBuilder, FWaterDataAtlasStorage_PopulatePagesForView, "FWaterDataAtlasStorage::PopulatePagesForView");

	bool& bTriggerRenderCapture = Desc.Stats == EWaterDataAtlasStats::Displacement ? WaterDataAtlasStorage::bTriggerRenderCaptureDisplacement : WaterDataAtlasStorage::bTriggerRenderCaptureNormal;
	RenderCaptureInterface::FScopedCapture RenderCapture(bTriggerRenderCapture, InGraphBuilder, TEXT("WaterDataAtlasStorage"));
	bTriggerRenderCapture = false;

	if (!InAtlasData.Ladder.IsEnabled() || !ensure(InView.bIsViewInfo) || InZones.IsEmpty())
	{
		return;
	}

	// Cull visible pages against each zone's full Z band and insert them into the hash table under that zone. One thread per (zone, theoretical page).
	{
		const int32 NumZones = FMath::Min(InZones.Num(), (int32)WATER_MAX_ZONES);

		FWaterPageCullCS::FParameters* PassParameters = InGraphBuilder.AllocParameters<FWaterPageCullCS::FParameters>();

		SetPageCullCommonParameters(PassParameters->Common, InGraphBuilder, InAtlasData, InView, InZones.Left(NumZones), InAtlasData);

		PassParameters->InMaxTheoreticalPageCount = InAtlasData.GetMaxTheoreticalPageCount();

		// The displacement stage unions the Z range across each zone's inputs.
		const FVector3d PreViewTranslation = InView.ViewMatrices.GetPreViewTranslation();

		for (int32 ZoneSlot = 0; ZoneSlot < WATER_MAX_ZONES; ++ZoneSlot)
		{
			const FBox Bounds = ZoneSlot < NumZones ? InZones[ZoneSlot].Bounds : FBox(ForceInit);
			PassParameters->InZoneBoundsZViewRelative[ZoneSlot] = Bounds.IsValid
				? FVector4f((float)(Bounds.Min.Z + PreViewTranslation.Z), (float)(Bounds.Max.Z + PreViewTranslation.Z), 0.0f, 0.0f)
				: FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
		}

		PassParameters->InMaxHorizontalDisplacement = WaterDisplacementBounds::GetMaxHorizontalDisplacement();

		TShaderMapRef<FWaterPageCullCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
		FComputeShaderUtils::AddPass(InGraphBuilder, RDG_EVENT_NAME("WaterPageCull(View: %i, Zones: %d)", InView.PrimaryViewIndex, NumZones), ComputeShader, PassParameters, FComputeShaderUtils::GetGroupCount(InAtlasData.GetMaxTheoreticalPageCount() * (uint32)NumZones, 64));
	}
}

void FWaterDataAtlasStorage::PopulatePagesForViewDeferred_RenderThread(FRDGBuilder& InGraphBuilder, const FWaterDataAtlasData& InAtlasData, const FWaterDataAtlasData& InShapeAtlasData, const FSceneView& InView, const FWaterZoneStaticInfo& InWaterStaticInfo, const FWaterZoneCullBounds& InZone)
{
	if (!InAtlasData.Ladder.IsEnabled() || !ensure(InView.bIsViewInfo) || (InZone.ZoneIndex < 0 || InZone.ZoneIndex >= WATER_MAX_ZONES))
	{
		return;
	}

	// No water info means no static surface height to place the tight cull box at. Dispatch nothing, so
	// every normals page of this zone is culled. A bit severe, but it makes missing water info visible.
	if (!InWaterStaticInfo.TextureArray)
	{
		return;
	}

	FWaterPageCullDeferredCS::FParameters* PassParameters = InGraphBuilder.AllocParameters<FWaterPageCullDeferredCS::FParameters>();

	// The common anchors carry the shape ladder (for shape-atlas sampling); the normals ladder walked by this pass gets its own anchors below.
	// The zone occupies slot 0.
	SetPageCullCommonParameters(PassParameters->Common, InGraphBuilder, InAtlasData, InView, MakeArrayView(&InZone, 1), InShapeAtlasData);

	for (uint32 LodIndex = 0; LodIndex < WATER_MAX_ANCHOR_LODS; ++LodIndex)
	{
		PassParameters->InNormalsLadderGridAnchors[LodIndex] = InAtlasData.LadderGridAnchors.PerLOD[LodIndex];
	}

	PassParameters->InPageResTotal = InShapeAtlasData.PageResTotal;
	PassParameters->InShapeAtlasNumRows = InShapeAtlasData.AtlasNumRows;
	PassParameters->InShapeHashTableSize = InShapeAtlasData.GetHashTableSize();
	PassParameters->InShapeOwnerViewIndex = InShapeAtlasData.ViewIndices->Find(InView.GetViewKey());
	PassParameters->InShapeHashTable = InGraphBuilder.CreateSRV(FRDGBufferSRVDesc(InShapeAtlasData.HashTableBuffer, PF_R32_UINT));
	PassParameters->InShapeSlotToAtlasPage = InShapeAtlasData.SlotToAtlasPageSRV;
	PassParameters->InShapeZonePageCount = InGraphBuilder.CreateSRV(FRDGBufferSRVDesc(InShapeAtlasData.ZonePageCountBuffer, PF_R32_UINT));
	// Reading the shape atlas as an SRV is what orders this pass after the shape generation writes in RDG.
	PassParameters->InShapeAtlas = InGraphBuilder.CreateSRV(FRDGTextureSRVDesc(InShapeAtlasData.AtlasRDGTexture));
	PassParameters->InShapeAtlasSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
	PassParameters->InNormalsAnchorExtent = InAtlasData.Ladder.AnchorPageExtent;
	PassParameters->InNormalsClipmapRes = InAtlasData.Ladder.ClipmapRes;
	PassParameters->InNormalsTheoreticalPageCount = InAtlasData.GetMaxTheoreticalPageCount();
	PassParameters->InWaterInfoTexture = InWaterStaticInfo.TextureArray;
	PassParameters->InWaterInfoTextureSize = FVector2f(InWaterStaticInfo.TextureArray->GetDesc().Extent);
	PassParameters->InWaterInfoNumSlices = (uint32)InWaterStaticInfo.NumSlices;

	const FVector3d PreViewTranslation = InView.ViewMatrices.GetPreViewTranslation();
	for (int32 SliceIndex = 0; SliceIndex < WATER_INFO_MAX_SLICES; ++SliceIndex)
	{
		const FVector4d& SliceAABB = InWaterStaticInfo.SliceAABBs[SliceIndex];
		PassParameters->InWaterInfoAABBsViewRelative[SliceIndex] = FVector4f(
			static_cast<float>(SliceAABB.X + PreViewTranslation.X),
			static_cast<float>(SliceAABB.Y + PreViewTranslation.Y),
			static_cast<float>(SliceAABB.Z + PreViewTranslation.X),
			static_cast<float>(SliceAABB.W + PreViewTranslation.Y));
	}

	PassParameters->InWaterInfoHeightExtentViewRelative = FVector2f(
		(float)((double)InWaterStaticInfo.HeightExtents.X + PreViewTranslation.Z),
		(float)((double)InWaterStaticInfo.HeightExtents.Y + PreViewTranslation.Z));

	TShaderMapRef<FWaterPageCullDeferredCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	FComputeShaderUtils::AddPass(InGraphBuilder, RDG_EVENT_NAME("WaterPageCullDeferred(View: %i, Zone: %d)", InView.PrimaryViewIndex, InZone.ZoneIndex), ComputeShader, PassParameters, FComputeShaderUtils::GetGroupCount(InAtlasData.GetMaxTheoreticalPageCount(), 64));
}

void FWaterDataAtlasStorage::EnqueuePageCountReadback_RenderThread(FRDGBuilder& InGraphBuilder, const FWaterDataAtlasData& InAtlasData)
{
	bool bQueuePageCountReadback = !PageCountReadback;
	bool bQueueZonePageCountReadback = !ZonePageCountReadback;

	// The copies record their fences in RDG async execute tasks; polling a fence before those finish races the recording.
	const bool bAreCopiesRecorded = FRDGBuilder::GetAsyncExecuteTask().IsCompleted();

	// Report the completed sample using the capacities from its source frame.
	if (bAreCopiesRecorded && PageCountReadback && PageCountReadback->IsReady())
	{
		if (const uint32* Data = static_cast<const uint32*>(PageCountReadback->Lock(sizeof(uint32))))
		{
			const uint32 AllocatedCapacity = PageCountReadbackAllocatedCapacity;
			const uint32 ActivePages = FMath::Min(Data[0], PageCountReadbackActiveCapacity);

			if (Desc.Stats == EWaterDataAtlasStats::Displacement)
			{
				SET_DWORD_STAT(STAT_WaterDisplacementAtlasActivePages, ActivePages);
				SET_FLOAT_STAT(STAT_WaterDisplacementAtlasUsagePct, AllocatedCapacity > 0 ? 100.0f * ActivePages / AllocatedCapacity : 0.0f);
			}
			else
			{
				SET_DWORD_STAT(STAT_WaterNormalsAtlasActivePages, ActivePages);
				SET_FLOAT_STAT(STAT_WaterNormalsAtlasUsagePct, AllocatedCapacity > 0 ? 100.0f * ActivePages / AllocatedCapacity : 0.0f);
			}

			PageCountReadback->Unlock();
			bQueuePageCountReadback = true;
		}
	}

	// Per-zone page counts of a previous frame: zones holding pages, and pages held by every zone but the largest.
	if (bAreCopiesRecorded && ZonePageCountReadback && ZonePageCountReadback->IsReady())
	{
		if (const uint32* ZoneCounts = static_cast<const uint32*>(ZonePageCountReadback->Lock(WATER_MAX_ZONES * sizeof(uint32))))
		{
			uint32 ZonesWithPages = 0;
			uint32 TotalPages = 0;
			uint32 LargestZonePages = 0;

			for (int32 ZoneIndex = 0; ZoneIndex < WATER_MAX_ZONES; ++ZoneIndex)
			{
				ZonesWithPages += ZoneCounts[ZoneIndex] > 0 ? 1u : 0u;
				TotalPages += ZoneCounts[ZoneIndex];
				LargestZonePages = FMath::Max(LargestZonePages, ZoneCounts[ZoneIndex]);
			}

			if (Desc.Stats == EWaterDataAtlasStats::Displacement)
			{
				SET_DWORD_STAT(STAT_WaterDisplacementAtlasZonesWithPages, ZonesWithPages);
				SET_DWORD_STAT(STAT_WaterDisplacementAtlasPagesOutsideLargestZone, TotalPages - LargestZonePages);
			}
			else
			{
				SET_DWORD_STAT(STAT_WaterNormalsAtlasZonesWithPages, ZonesWithPages);
				SET_DWORD_STAT(STAT_WaterNormalsAtlasPagesOutsideLargestZone, TotalPages - LargestZonePages);
			}

			ZonePageCountReadback->Unlock();
			bQueueZonePageCountReadback = true;
		}
	}

	if (bQueueZonePageCountReadback)
	{
		if (!ZonePageCountReadback)
		{
			ZonePageCountReadback = MakeShared<FRHIGPUBufferReadback, ESPMode::ThreadSafe>(FName(Names.ZonePageCountReadback));
		}

		// Reset now because the copy is deferred until graph execution.
		ZonePageCountReadback->ResetReady();
		AddReadbackBufferPass(InGraphBuilder, RDG_EVENT_NAME("WaterDataAtlasZonePageCountReadback"), InAtlasData.ZonePageCountBuffer,
			[Readback = ZonePageCountReadback, ZoneCountBuffer = InAtlasData.ZonePageCountBuffer](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				Readback->EnqueueCopy(RHICmdList, ZoneCountBuffer->GetRHI(), WATER_MAX_ZONES * sizeof(uint32));
			});
	}

	if (bQueuePageCountReadback)
	{
		if (!PageCountReadback)
		{
			PageCountReadback = MakeShared<FRHIGPUBufferReadback, ESPMode::ThreadSafe>(FName(Names.PageCountReadback));
		}

		PageCountReadback->ResetReady();

		PageCountReadbackActiveCapacity = InAtlasData.AtlasPageCapacity;
		PageCountReadbackAllocatedCapacity = AllocatedParams_RT.PageCapacity;

		AddReadbackBufferPass(InGraphBuilder, RDG_EVENT_NAME("WaterDataAtlasPageCountReadback"), InAtlasData.ArgsBuffer,
			[Readback = PageCountReadback, ArgsBuffer = InAtlasData.ArgsBuffer](FRDGAsyncTask, FRHICommandList& RHICmdList)
			{
				// The page-pool counter at [0].
				Readback->EnqueueCopy(RHICmdList, ArgsBuffer->GetRHI(), sizeof(uint32));
			});
	}
}

FWaterDataAtlasSRVs FWaterDataAtlasStorage::GetPrevFrameSRVs_RenderThread() const
{
	FWaterDataAtlasSRVs SRVs;
	const uint32 PrevFrameSetIndex = CurrentSetIndex_RT ^ 1u;
	const bool bDoubleBuffered = IsDoubleBuffered_RenderThread();
	SRVs.AtlasSRV = bDoubleBuffered && AtlasSRVs[PrevFrameSetIndex] ? AtlasSRVs[PrevFrameSetIndex] : FallbackAtlasSRV;
	SRVs.HashTableSRV = bDoubleBuffered && PageHashTableSRVs[PrevFrameSetIndex] ? PageHashTableSRVs[PrevFrameSetIndex] : FallbackHashTableSRV;
	SRVs.SlotToAtlasPageSRV = bDoubleBuffered && SlotToAtlasPageSRVs[PrevFrameSetIndex] ? SlotToAtlasPageSRVs[PrevFrameSetIndex] : FallbackSlotToAtlasPageSRV;
	return SRVs;
}

void FWaterDataAtlasStorage::FlipSets_RenderThread()
{
	if (IsDoubleBuffered_RenderThread())
	{
		CurrentSetIndex_RT ^= 1u;
	}
}

void FWaterDataAtlasStorage::PopulatePagesForPositions_RenderThread(FRDGBuilder& InGraphBuilder, const FWaterDataAtlasData& InAtlasData, FRDGBufferSRVRef InPositionsSRV, uint32 InNumPositions)
{
	if (!InAtlasData.Ladder.IsEnabled())
	{
		return;
	}

	TShaderMapRef<FWaterPopulatePagesForPositionsCS> CS(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	FWaterPopulatePagesForPositionsCS::FParameters* Params = InGraphBuilder.AllocParameters<FWaterPopulatePagesForPositionsCS::FParameters>();
	Params->InOwnerViewKey = InAtlasData.OwnerViewKey;
	Params->InOwnerViewIndex = InAtlasData.GetOwnerViewIndex();
	Params->InPositions = InPositionsSRV;
	Params->InNumPositions = InNumPositions;
	Params->InPageExtentLOD0 = InAtlasData.Ladder.AnchorPageExtent;
	SetWaterLadderGridAnchorParameters(Params->LadderGridAnchors, InAtlasData.LadderGridAnchors);
	Params->InAtlasPageCapacity = InAtlasData.AtlasPageCapacity;
	Params->OutAtlasArgs = InGraphBuilder.CreateUAV(FRDGBufferUAVDesc(InAtlasData.ArgsBuffer, PF_R32_UINT));
	Params->RWHashTable = InAtlasData.HashTableUAV;
	Params->HashTableSize = InAtlasData.GetHashTableSize();
	Params->OutHashTablePayload = InAtlasData.HashTablePayloadUAV;
	Params->OutSlotToAtlasPage = InAtlasData.SlotToAtlasPageUAV;
	Params->OutAtlasPageToSlot = InAtlasData.AtlasPageToSlotUAV;
	Params->OutZonePageCount = InAtlasData.ZonePageCountUAV;
	Params->OutZonePageList = InAtlasData.ZonePageListUAV;
	Params->InZonePageListStride = InAtlasData.GetZonePageListStride();

	FComputeShaderUtils::AddPass(InGraphBuilder, RDG_EVENT_NAME("WaterPopulatePagesForPositions"), CS, Params, FComputeShaderUtils::GetGroupCount(InNumPositions, 64));
}
