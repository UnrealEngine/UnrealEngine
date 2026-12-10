// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		return UE::SkinningCache::IsEnabled(Parameters.Platform);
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

bool FSkinningDynamicMeshBounds::IsSupported()
{
	return DoesPlatformSupportDynamicMeshBounds(GMaxRHIShaderPlatform);
}

UE::SkinningDynamicMeshBounds::FRange FSkinningDynamicMeshBounds::Allocate(int32 NumSlots)
{
	const UE::SkinningDynamicMeshBounds::FRange Range{ .FirstSlot = SlotAllocator.Allocate(NumSlots), .NumSlots = NumSlots };
	PendingClears.SetNum(SlotAllocator.GetMaxSize(), false);
	PendingClears.SetRange(Range.FirstSlot, NumSlots, true);
	return Range;
}

void FSkinningDynamicMeshBounds::Free(UE::SkinningDynamicMeshBounds::FRange& Range)
{
	if (!Range.IsSet())
	{
		return;
	}

	PendingClears.SetRange(Range.FirstSlot, Range.NumSlots, false);
	SlotAllocator.Free(Range.FirstSlot, Range.NumSlots);
	Range = {};
}

TArray<uint32> FSkinningDynamicMeshBounds::TakePendingClears()
{
	TArray<uint32> Clears;
	Clears.Reserve(PendingClears.CountSetBits());

	for (TConstSetBitIterator<> It(PendingClears); It; ++It)
	{
		Clears.Add(uint32(It.GetIndex()));
	}

	PendingClears.Init(false, PendingClears.Num());
	return Clears;
}

FRDGBufferRef FSkinningDynamicMeshBounds::Update(FRDGBuilder& GraphBuilder, ERDGPassFlags PassFlags, const UE::Tasks::FTask& PrerequisiteClearTask)
{
	const uint32 NumSlots = GetNumSlots();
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

	using FClearsTask = UE::Tasks::TTask<TArray<uint32>>;
	FClearsTask& ClearsTask = *GraphBuilder.AllocObject<FClearsTask>(UE::Tasks::Launch(UE_SOURCE_LOCATION, [this]
	{
		return TakePendingClears();
	}, UE::Tasks::Prerequisites(PrerequisiteClearTask), UE::Tasks::ETaskPriority::Normal, UE::Tasks::EExtendedTaskPriority::Inline));

	FRDGBufferRef ClearBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateUploadDesc(sizeof(uint32), 1), TEXT("Skinning.DynamicMeshBoundsClears"), [&ClearsTask]
	{
		return FMath::Max(uint32(ClearsTask.GetResult().Num()), 1u);
	});

	GraphBuilder.QueueBufferUpload(ClearBuffer,
		[&ClearsTask]() -> const void*
		{
			return ClearsTask.GetResult().GetData();
		},
		[&ClearsTask]
		{
			return uint64(ClearsTask.GetResult().Num()) * sizeof(uint32);
		});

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
		[PassParameters, &ClearsTask]()
	{
		const int32 NumClears = ClearsTask.GetResult().Num();
		PassParameters->NumClears = uint32(NumClears);
		return FComputeShaderUtils::GetGroupCount(NumClears, int32(FClearSkinningDynamicMeshBoundsCS::ThreadGroupSize));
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

	FRDGBufferDesc SlotCopyDesc = FRDGBufferDesc::CreateByteAddressDesc(NumSlotBytes);
	SlotCopyDesc.Usage |= EBufferUsageFlags::SourceCopy;

	FRDGBufferRef SlotCopy = GraphBuilder.CreateBuffer(SlotCopyDesc, TEXT("Skinning.DynamicMeshBoundsReadbackCopy"));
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
