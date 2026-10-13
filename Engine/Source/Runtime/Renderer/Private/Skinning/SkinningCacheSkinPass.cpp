// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningCacheSkinPass.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "SceneUniformBuffer.h"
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
		SHADER_PARAMETER_SRV(Buffer<uint>, SlotList)
		SHADER_PARAMETER_SRV(Buffer<float>, SourcePositions)
		SHADER_PARAMETER_SRV(Buffer<float4>, SourceTangents)
		SHADER_PARAMETER_SRV(Buffer<uint>, Weights)
		SHADER_PARAMETER_SRV(Buffer<uint>, WeightLookup)
		SHADER_PARAMETER_UAV(RWByteAddressBuffer, OutVertices)
		SHADER_PARAMETER(uint32, PrimitiveIndex)
		SHADER_PARAMETER(uint32, NumVertices)
		SHADER_PARAMETER(uint32, FirstSkinRecord)
		SHADER_PARAMETER(uint32, PreviousPositionsByteOffset)
		SHADER_PARAMETER(uint32, WeightStride)
		SHADER_PARAMETER(uint32, MaxInfluences)
		SHADER_PARAMETER(uint32, WeightIndexSize)
		SHADER_PARAMETER(uint32, WeightSize)
		SHADER_PARAMETER(uint32, bVariableInfluences)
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
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SlotList)
	RDG_BUFFER_ACCESS_ARRAY(Outputs)
END_SHADER_PARAMETER_STRUCT()

bool UE::SkinningCache::FLODSource::Init(FRHICommandListBase& RHICmdList, const FSkeletalMeshLODRenderData& LODData)
{
	const FSkinWeightDataVertexBuffer* WeightData = LODData.SkinWeightVertexBuffer.GetDataVertexBuffer();
	FRHIShaderResourceView* SourcePositions = LODData.StaticVertexBuffers.PositionVertexBuffer.GetSRV();
	FRHIShaderResourceView* SourceTangents = LODData.StaticVertexBuffers.StaticMeshVertexBuffer.GetTangentsSRV();
	const bool bVariable = LODData.SkinWeightVertexBuffer.GetVariableBonesPerVertex();
	FRHIShaderResourceView* Lookup = bVariable ? LODData.SkinWeightVertexBuffer.GetLookupVertexBuffer()->GetSRV() : nullptr;

	if (!WeightData || !WeightData->VertexBufferRHI || !SourcePositions || !SourceTangents || (bVariable && !Lookup))
	{
		return false;
	}

	Positions = SourcePositions;
	Tangents = SourceTangents;
	NumVertices = LODData.GetNumVertices();
	bVariableInfluences = bVariable;
	WeightStride = LODData.SkinWeightVertexBuffer.GetConstantInfluencesVertexStride();
	MaxInfluences = LODData.SkinWeightVertexBuffer.GetMaxBoneInfluences();
	WeightIndexSize = LODData.SkinWeightVertexBuffer.GetBoneIndexByteSize();
	WeightSize = LODData.SkinWeightVertexBuffer.GetBoneWeightByteSize();

	// A byte view lets one shader path decode both constant and variable influence layouts.
	Weights = RHICmdList.CreateShaderResourceView(WeightData->VertexBufferRHI, FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(PF_R8_UINT));
	WeightLookup = Lookup ? Lookup : Weights.GetReference();
	return true;
}

void UE::SkinningCache::AddSkinPass(
	FRDGBuilder& GraphBuilder,
	ERDGPassFlags PassFlags,
	TRDGUniformBufferRef<FSceneUniformParameters> SceneUniformBuffer,
	TConstArrayView<UE::SkinningCache::FSkinDispatch> Dispatches,
	TConstArrayView<uint32> SlotList,
	TConstArrayView<FRDGBufferRef> Outputs)
{
	if (Dispatches.IsEmpty())
	{
		return;
	}

	FSkinningCacheSkinPassParameters* PassParameters = GraphBuilder.AllocParameters<FSkinningCacheSkinPassParameters>();
	PassParameters->Scene = SceneUniformBuffer;
	PassParameters->SlotList = GraphBuilder.CreateSRV(CreateUploadBuffer(GraphBuilder, TEXT("SkinningCache.SlotList"), SlotList, ERDGInitialDataFlags::NoCopy), PF_R32_UINT);

	for (FRDGBufferRef Output : Outputs)
	{
		PassParameters->Outputs.Emplace(Output, ERHIAccess::UAVCompute);
	}

	TShaderMapRef<FSkinningCacheSkinCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	GraphBuilder.AddPass(
		RDG_EVENT_NAME("Skin (%d dispatches, %d records)", Dispatches.Num(), SlotList.Num() / 2),
		PassParameters,
		PassFlags | ERDGPassFlags::NeverCull,
		[PassParameters, ComputeShader, Dispatches](FRHIComputeCommandList& RHICmdList)
	{
		FSkinningCacheSkinCS::FParameters Parameters;
		Parameters.Scene = PassParameters->Scene;
		Parameters.SlotList = PassParameters->SlotList->GetRHI();

		FRHIBuffer* OutputBuffer = nullptr;
		FUnorderedAccessViewRHIRef Output;

		for (const UE::SkinningCache::FSkinDispatch& Dispatch : Dispatches)
		{
			const UE::SkinningCache::FLODSource& Source = *Dispatch.Source;

			if (Dispatch.OutputBuffer->GetRHI() != OutputBuffer)
			{
				OutputBuffer = Dispatch.OutputBuffer->GetRHI();
				Output = RHICmdList.CreateUnorderedAccessView(OutputBuffer, FRHIViewDesc::CreateBufferUAV().SetType(FRHIViewDesc::EBufferType::Raw));
			}

			Parameters.SourcePositions = Source.Positions;
			Parameters.SourceTangents = Source.Tangents;
			Parameters.Weights = Source.Weights;
			Parameters.WeightLookup = Source.WeightLookup;
			Parameters.OutVertices = Output;
			Parameters.PreviousPositionsByteOffset = Dispatch.PreviousPositionsByteOffset;
			Parameters.PrimitiveIndex = Dispatch.PrimitiveIndex;
			Parameters.NumVertices = Source.NumVertices;
			Parameters.WeightStride = Source.WeightStride;
			Parameters.MaxInfluences = Source.MaxInfluences;
			Parameters.WeightIndexSize = Source.WeightIndexSize;
			Parameters.WeightSize = Source.WeightSize;
			Parameters.bVariableInfluences = Source.bVariableInfluences ? 1u : 0u;

			const uint32 NumVertexGroups = FMath::DivideAndRoundUp(Source.NumVertices, FSkinningCacheSkinCS::ThreadGroupSize);
			const uint32 MaxSlotsPerDispatch = uint32(GRHIMaxDispatchThreadGroupsPerDimension.Y);

			for (uint32 FirstSlot = 0; FirstSlot < Dispatch.NumRecords; FirstSlot += MaxSlotsPerDispatch)
			{
				Parameters.FirstSkinRecord = Dispatch.FirstSkinRecord + FirstSlot;
				FComputeShaderUtils::Dispatch(RHICmdList, ComputeShader, Parameters, FIntVector(NumVertexGroups, FMath::Min(Dispatch.NumRecords - FirstSlot, MaxSlotsPerDispatch), 1));
			}
		}
	});
}
