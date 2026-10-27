// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningDynamicMeshBounds.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GPUSkinCache.h"
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderUtils.h"
#include "ShaderCompilerCore.h"
#include "ShaderParameterStruct.h"
#include "Skinning/SkinningCacheStorage.h"
#include "SystemTextures.h"
#include "UnifiedBuffer.h"

class FClearSkinningDynamicMeshBoundsCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FClearSkinningDynamicMeshBoundsCS);
	SHADER_USE_PARAMETER_STRUCT(FClearSkinningDynamicMeshBoundsCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, Clears)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<int4>, OutDynamicMeshBounds)
		SHADER_PARAMETER(uint32, NumClears)
	END_SHADER_PARAMETER_STRUCT()

	static constexpr uint32 ThreadGroupSize = 64;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return UE::SkinningCache::IsAvailable(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.CompilerFlags.Add(CFLAG_WarningsAsErrors);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
	}
};

IMPLEMENT_GLOBAL_SHADER(FClearSkinningDynamicMeshBoundsCS, "/Engine/Private/Skinning/SkinningDynamicMeshBounds.usf", "ClearDynamicMeshBoundsCS", SF_Compute);

RDG_REGISTER_BLACKBOARD_STRUCT(UE::SkinningDynamicMeshBounds::FShaderParameters);

UE::SkinningDynamicMeshBounds::FShaderParameters UE::SkinningDynamicMeshBounds::GetShaderParameters(FRDGBuilder& GraphBuilder)
{
	if (const FShaderParameters* Parameters = GraphBuilder.Blackboard.Get<FShaderParameters>())
	{
		return *Parameters;
	}

	FShaderParameters& Parameters = GraphBuilder.Blackboard.Create<FShaderParameters>();
	Parameters.SkinningDynamicMeshBoundsBuffer = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, sizeof(FIntVector4)));
	return Parameters;
}

UE::SkinningDynamicMeshBounds::FRange FSkinningDynamicMeshBounds::FAllocator::Allocate(int32 NumSlots)
{
	const UE::SkinningDynamicMeshBounds::FRange Range{ .FirstSlot = Bounds.SlotAllocator.Allocate(NumSlots), .NumSlots = NumSlots };

	for (int32 Slot = Range.FirstSlot; Slot < Range.FirstSlot + NumSlots; ++Slot)
	{
		Clears.Add(uint32(Slot));
	}

	return Range;
}

bool FSkinningDynamicMeshBounds::IsSupported()
{
	return DoesPlatformSupportDynamicMeshBounds(GMaxRHIShaderPlatform);
}

void FSkinningDynamicMeshBounds::Free(UE::SkinningDynamicMeshBounds::FRange& Range)
{
	if (!Range.IsSet())
	{
		return;
	}

	SlotAllocator.Free(Range.FirstSlot, Range.NumSlots);
	Range = {};
}

FRDGBufferRef FSkinningDynamicMeshBounds::Update(FRDGBuilder& GraphBuilder, ERDGPassFlags PassFlags, uint32 NumSlots, const FAllocator& Allocator)
{
	check(&Allocator.Bounds == this);

	const TArray<uint32>& Clears = Allocator.GetClears();
	const uint32 NumElementsPerSlot = SKINNING_DYNAMIC_MESH_BOUNDS_NUM_ELEMENTS_PER_SLOT;

	// Without slots no writer references a slot, so the returned buffer is never written.
	if (NumSlots == 0)
	{
		return GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FIntVector4), NumElementsPerSlot), TEXT("Skinning.NoDynamicMeshBounds"));
	}

	// Resizing copies the held slots; a power of two capacity keeps slot churn at the end from resizing every frame.
	const uint32 NumCapacitySlots = FMath::RoundUpToPowerOfTwo(NumSlots);
	const FRDGBufferDesc Desc = FRDGBufferDesc::CreateStructuredDesc(sizeof(FIntVector4), NumElementsPerSlot * NumCapacitySlots);
	FRDGBufferRef BoundsBuffer = ResizeBufferIfNeeded(GraphBuilder, Buffer, Desc, TEXT("Skinning.DynamicMeshBounds"));

	UE::SkinningDynamicMeshBounds::FShaderParameters& ShaderParameters = GraphBuilder.Blackboard.GetOrCreate<UE::SkinningDynamicMeshBounds::FShaderParameters>();
	ShaderParameters.SkinningDynamicMeshBoundsBuffer = GraphBuilder.CreateSRV(BoundsBuffer);
	ShaderParameters.SkinningDynamicMeshBoundsMax = NumSlots;

	FRDGBufferRef ClearBuffer = UE::SkinningCache::CreateDeferredUploadBuffer(GraphBuilder, TEXT("Skinning.DynamicMeshBoundsClears"), Clears);

	FClearSkinningDynamicMeshBoundsCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FClearSkinningDynamicMeshBoundsCS::FParameters>();
	PassParameters->Clears = GraphBuilder.CreateSRV(ClearBuffer, PF_R32_UINT);
	PassParameters->OutDynamicMeshBounds = GraphBuilder.CreateUAV(BoundsBuffer);

	TShaderMapRef<FClearSkinningDynamicMeshBoundsCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	FComputeShaderUtils::AddPass(
		GraphBuilder,
		RDG_EVENT_NAME("ClearDynamicMeshBounds"),
		PassFlags,
		ComputeShader,
		FClearSkinningDynamicMeshBoundsCS::FParameters::FTypeInfo::GetStructMetadata(),
		PassParameters,
		[PassParameters, &Clears]()
	{
		PassParameters->NumClears = uint32(Clears.Num());
		return FComputeShaderUtils::GetGroupCount(Clears.Num(), int32(FClearSkinningDynamicMeshBoundsCS::ThreadGroupSize));
	});

	return BoundsBuffer;
}

FRDGBufferRef FSkinningDynamicMeshBounds::RegisterBuffer(FRDGBuilder& GraphBuilder) const
{
	return Buffer ? GraphBuilder.RegisterExternalBuffer(Buffer) : nullptr;
}

#if !UE_BUILD_SHIPPING
TUniquePtr<FSkinningDynamicMeshBounds::FReadback> FSkinningDynamicMeshBounds::ReadBack(FRDGBuilder& GraphBuilder, uint32 Slot) const
{
	FRDGBufferRef BoundsBuffer = RegisterBuffer(GraphBuilder);
	if (!BoundsBuffer)
	{
		return nullptr;
	}

	const uint32 NumSlotBytes = SKINNING_DYNAMIC_MESH_BOUNDS_NUM_ELEMENTS_PER_SLOT * sizeof(FIntVector4);
	TUniquePtr<FReadback> Readback = MakeUnique<FReadback>();

	FRDGBufferRef SlotCopy = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateByteAddressDesc(NumSlotBytes), TEXT("Skinning.DynamicMeshBoundsReadbackCopy"));
	AddCopyBufferPass(GraphBuilder, SlotCopy, 0, BoundsBuffer, Slot * NumSlotBytes, NumSlotBytes);
	AddEnqueueCopyPass(GraphBuilder, &Readback->Readback, SlotCopy, NumSlotBytes);
	return Readback;
}

TOptional<FBox3f> FSkinningDynamicMeshBounds::FReadback::GetBounds()
{
	const FIntVector4* Bounds = static_cast<const FIntVector4*>(Readback.Lock(SKINNING_DYNAMIC_MESH_BOUNDS_NUM_ELEMENTS_PER_SLOT * sizeof(FIntVector4)));
	const FVector3f BoundsMin(float(Bounds[0].X), float(Bounds[0].Y), float(Bounds[0].Z));
	const FVector3f BoundsMax(float(Bounds[1].X), float(Bounds[1].Y), float(Bounds[1].Z));
	Readback.Unlock();

	const bool bIsCleared = BoundsMin.X > BoundsMax.X;
	if (bIsCleared)
	{
		return {};
	}

	return FBox3f(BoundsMin, BoundsMax);
}
#endif
