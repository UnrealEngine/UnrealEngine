// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningCacheSkinPass.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "SceneUniformBuffer.h"
#include "SkeletalRenderPublic.h"
#include "ShaderCompilerCore.h"
#include "ShaderParameterStruct.h"

class FSkinningCacheSkinCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FSkinningCacheSkinCS);
	SHADER_USE_PARAMETER_STRUCT(FSkinningCacheSkinCS, FGlobalShader);

	static constexpr uint32 ThreadGroupSize = UE::SkinningCache::SkinThreadGroupSize;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
		SHADER_PARAMETER_SRV(Buffer<uint>, SlotWrites)
		SHADER_PARAMETER_SRV(Buffer<float>, SourcePositions)
		SHADER_PARAMETER_SRV(Buffer<float4>, SourceTangents)
		SHADER_PARAMETER_SRV(Buffer<uint>, Weights)
		SHADER_PARAMETER_SRV(Buffer<uint>, WeightLookup)
		SHADER_PARAMETER_UAV(RWByteAddressBuffer, OutVertices)
		SHADER_PARAMETER(uint32, NumVertices)
		SHADER_PARAMETER(uint32, FirstSlotWrite)
		SHADER_PARAMETER(uint32, NumPoseBytes)
		SHADER_PARAMETER(uint32, WeightStride)
		SHADER_PARAMETER(uint32, MaxInfluences)
		SHADER_PARAMETER(uint32, WeightIndexSize)
		SHADER_PARAMETER(uint32, WeightSize)
		SHADER_PARAMETER(uint32, bVariableInfluences)
		SHADER_PARAMETER(uint32, bHasHighPrecisionTangents)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		OutEnvironment.CompilerFlags.Add(CFLAG_WarningsAsErrors);
		OutEnvironment.CompilerFlags.Add(CFLAG_HLSL2021);
		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
	}
};

IMPLEMENT_GLOBAL_SHADER(FSkinningCacheSkinCS, "/Engine/Private/Skinning/SkinningCache.usf", "SkinningCacheSkinCS", SF_Compute);

BEGIN_SHADER_PARAMETER_STRUCT(FSkinningCacheSkinPassParameters, )
	SHADER_PARAMETER_RDG_UNIFORM_BUFFER(FSceneUniformParameters, Scene)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SlotWrites)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, OutVertices)
END_SHADER_PARAMETER_STRUCT()

bool UE::SkinningCache::FLODSource::Init(FRHICommandListBase& RHICmdList, const FSkeletalMeshLODRenderData& LODData, const FSkinWeightVertexBufferInfo& SkinWeights)
{
	FRHIShaderResourceView* WeightView = SkinWeights.InputWeightStreamSRV.GetReference();
	FRHIBuffer* WeightBuffer = WeightView ? WeightView->GetBuffer() : nullptr;
	FRHIShaderResourceView* SourcePositions = LODData.StaticVertexBuffers.PositionVertexBuffer.GetSRV();
	FRHIShaderResourceView* SourceTangents = LODData.StaticVertexBuffers.StaticMeshVertexBuffer.GetTangentsSRV();
	const bool bVariable = (SkinWeights.BoneInfluenceType == GPUSkinBoneInfluenceType::UnlimitedBoneInfluence);
	FRHIShaderResourceView* Lookup = bVariable ? SkinWeights.InputWeightLookupStreamSRV.GetReference() : nullptr;

	if (!WeightBuffer || !SourcePositions || !SourceTangents || (bVariable && !Lookup))
	{
		return false;
	}

	Positions = SourcePositions;
	Tangents = SourceTangents;
	NumVertices = LODData.GetNumVertices();
	bHasHighPrecisionTangents = LODData.StaticVertexBuffers.StaticMeshVertexBuffer.GetUseHighPrecisionTangentBasis();
	NumPoseBytes = UE::HLSL::GetSkinningCacheNumPoseBytes(NumVertices, bHasHighPrecisionTangents);
	bVariableInfluences = bVariable;
	WeightStride = SkinWeights.InputWeightStride;
	MaxInfluences = SkinWeights.MaxBoneInfluences;
	WeightIndexSize = SkinWeights.InputWeightIndexSize & 0xFF;
	WeightSize = SkinWeights.InputWeightIndexSize >> 8;

	// A byte view lets one shader path decode both constant and variable influence layouts.
	Weights = RHICmdList.CreateShaderResourceView(WeightBuffer, FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(PF_R8_UINT));
	WeightLookup = Lookup ? Lookup : Weights.GetReference();
	return true;
}

void UE::SkinningCache::AddSkinPass(
	FRDGBuilder& GraphBuilder,
	ERDGPassFlags PassFlags,
	TRDGUniformBufferRef<FSceneUniformParameters> SceneUniformBuffer,
	const TArray<UE::SkinningCache::FSlotWriteDispatch>& SlotWriteDispatches,
	const TArray<uint32>& SlotWrites,
	FRDGBufferRef Output)
{
	const auto GetNumSlotWriteWords = [&SlotWrites]()
	{
		return FMath::Max(uint32(SlotWrites.Num()), 1u);
	};

	const auto GetSlotWriteData = [&SlotWrites]() -> const void*
	{
		return SlotWrites.GetData();
	};

	const auto GetNumSlotWriteBytes = [&SlotWrites]() -> uint64
	{
		return SlotWrites.Num() * sizeof(uint32);
	};

	FRDGBufferRef SlotWriteBuffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateUploadDesc(sizeof(uint32), 1), TEXT("SkinningCache.SlotWrites"), GetNumSlotWriteWords);
	GraphBuilder.QueueBufferUpload(SlotWriteBuffer, GetSlotWriteData, GetNumSlotWriteBytes);

	FSkinningCacheSkinPassParameters* PassParameters = GraphBuilder.AllocParameters<FSkinningCacheSkinPassParameters>();
	PassParameters->Scene = SceneUniformBuffer;
	PassParameters->SlotWrites = GraphBuilder.CreateSRV(SlotWriteBuffer, PF_R32_UINT);
	PassParameters->OutVertices = GraphBuilder.CreateUAV(Output);

	TShaderMapRef<FSkinningCacheSkinCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("Skin"),
		PassParameters,
		PassFlags | ERDGPassFlags::NeverCull,
		[PassParameters, ComputeShader, &SlotWriteDispatches](FRHIComputeCommandList& RHICmdList)
	{
		if (SlotWriteDispatches.IsEmpty())
		{
			return;
		}

		FSkinningCacheSkinCS::FParameters Parameters;
		Parameters.Scene = PassParameters->Scene;
		Parameters.SlotWrites = PassParameters->SlotWrites->GetRHI();
		Parameters.OutVertices = PassParameters->OutVertices->GetRHI();

		for (const UE::SkinningCache::FSlotWriteDispatch& SlotWriteDispatch : SlotWriteDispatches)
		{
			const UE::SkinningCache::FLODSource& Source = SlotWriteDispatch.Source;

			Parameters.SourcePositions = Source.Positions;
			Parameters.SourceTangents = Source.Tangents;
			Parameters.Weights = Source.Weights;
			Parameters.WeightLookup = Source.WeightLookup;
			Parameters.NumPoseBytes = Source.NumPoseBytes;
			Parameters.bHasHighPrecisionTangents = Source.bHasHighPrecisionTangents ? 1 : 0;
			Parameters.NumVertices = Source.NumVertices;
			Parameters.WeightStride = Source.WeightStride;
			Parameters.MaxInfluences = Source.MaxInfluences;
			Parameters.WeightIndexSize = Source.WeightIndexSize;
			Parameters.WeightSize = Source.WeightSize;
			Parameters.bVariableInfluences = Source.bVariableInfluences ? 1u : 0u;

			const uint32 NumVertexGroups = FMath::DivideAndRoundUp(Source.NumVertices, FSkinningCacheSkinCS::ThreadGroupSize);
			const uint32 MaxSlotWritesPerDispatch = uint32(GRHIMaxDispatchThreadGroupsPerDimension.Y);

			for (uint32 SlotWriteOffset = 0; SlotWriteOffset < SlotWriteDispatch.NumSlotWrites; SlotWriteOffset += MaxSlotWritesPerDispatch)
			{
				const uint32 NumDispatchSlotWrites = FMath::Min(SlotWriteDispatch.NumSlotWrites - SlotWriteOffset, MaxSlotWritesPerDispatch);
				Parameters.FirstSlotWrite = SlotWriteDispatch.FirstSlotWrite + SlotWriteOffset;
				FComputeShaderUtils::Dispatch(RHICmdList, ComputeShader, Parameters, FIntVector(NumVertexGroups, NumDispatchSlotWrites, 1));
			}
		}
	});
}
