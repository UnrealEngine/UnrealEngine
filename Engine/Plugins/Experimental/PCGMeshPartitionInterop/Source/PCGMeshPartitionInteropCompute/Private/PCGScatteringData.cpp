// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGScatteringData.h"

#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIGlobals.h"
#include "ShaderParameterStruct.h"

DEFINE_LOG_CATEGORY_STATIC(LogPCGScatteringData, Log, All);

namespace UE::MeshPartition::PCGScatteringData
{
	class FPCGScatteringDataCS : public FGlobalShader
	{
		DECLARE_GLOBAL_SHADER(FPCGScatteringDataCS);
		SHADER_USE_PARAMETER_STRUCT(FPCGScatteringDataCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray, MaskTexture)
			SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, LayerInfo)
			SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, TileCoords)
			SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, OutSeeds)
			SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, OutNumThreads)
			SHADER_PARAMETER(int32, NumSlices)
			SHADER_PARAMETER(FIntPoint, UnpaddedResolution)
			SHADER_PARAMETER(int32, MaxSeeds)
		END_SHADER_PARAMETER_STRUCT()

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), 64);
		}
	};
}

IMPLEMENT_GLOBAL_SHADER(UE::MeshPartition::PCGScatteringData::FPCGScatteringDataCS, "/PCGMeshPartitionInteropShaders/PCGScatteringData.usf", "MainCS", SF_Compute);

namespace UE::MeshPartition::PCGScatteringData
{
	FScatteringDataOutputs AddScatteringDataPass(FRDGBuilder& GraphBuilder, FRDGTextureRef MaskTexture, FRDGBufferRef LayerInfoBuffer, FRDGBufferRef TileCoordsBuffer, FIntPoint UnpaddedResolution, int32 TotalCells)
	{
		FScatteringDataOutputs Outputs;

		if (!MaskTexture || !LayerInfoBuffer || !TileCoordsBuffer || TotalCells <= 0)
		{
			UE_LOGF(LogPCGScatteringData, Error, "PCGScatteringData::AddScatteringDataPass: null input resource or invalid cell count.");
			return Outputs;
		}

		// Single-dimension dispatch: the RHI group-count cap bounds TotalCells, which also keeps the seeds byte size within range.
		const int64 MaxCells = FMath::Min<int64>(static_cast<int64>(GRHIMaxDispatchThreadGroupsPerDimension.X) * 64, MAX_int32 / 16);
		if (TotalCells > MaxCells)
		{
			UE_LOGF(LogPCGScatteringData, Error, "PCGScatteringData::AddScatteringDataPass: TotalCells %d exceeds the dispatchable maximum %d; skipping.", TotalCells, static_cast<int32>(MaxCells));
			return Outputs;
		}

		// Worst case every checked cell is populated, so TotalCells bounds the seed count exactly.
		// Byte-address so downstream raw buffer data interfaces can create views on it directly; SourceCopy for GPU->CPU readback.
		FRDGBufferDesc SeedsDesc = FRDGBufferDesc::CreateByteAddressDesc(static_cast<uint32>(TotalCells) * 4u * sizeof(uint32));
		SeedsDesc.Usage |= BUF_SourceCopy;
		Outputs.Seeds = GraphBuilder.CreateBuffer(SeedsDesc, TEXT("PCGScatteringData.Seeds"));
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Outputs.Seeds), 0u);

		FRDGBufferDesc NumThreadsDesc = FRDGBufferDesc::CreateByteAddressDesc(sizeof(uint32));
		NumThreadsDesc.Usage |= BUF_SourceCopy;
		Outputs.NumThreads = GraphBuilder.CreateBuffer(NumThreadsDesc, TEXT("PCGScatteringData.NumThreads"));

		const uint32 InitialNumThreads[1] = { 0 };
		GraphBuilder.QueueBufferUpload(Outputs.NumThreads, InitialNumThreads, sizeof(InitialNumThreads));

		FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
		TShaderMapRef<FPCGScatteringDataCS> ComputeShader(ShaderMap);

		FPCGScatteringDataCS::FParameters* Parameters = GraphBuilder.AllocParameters<FPCGScatteringDataCS::FParameters>();
		Parameters->MaskTexture = MaskTexture;
		Parameters->LayerInfo = GraphBuilder.CreateSRV(LayerInfoBuffer);
		Parameters->TileCoords = GraphBuilder.CreateSRV(TileCoordsBuffer);
		Parameters->OutSeeds = GraphBuilder.CreateUAV(Outputs.Seeds);
		Parameters->OutNumThreads = GraphBuilder.CreateUAV(Outputs.NumThreads);
		Parameters->NumSlices = MaskTexture->Desc.ArraySize;
		Parameters->UnpaddedResolution = UnpaddedResolution;
		Parameters->MaxSeeds = TotalCells;

		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("PCGScatteringData(%d cells, %d layers)", TotalCells, MaskTexture->Desc.ArraySize),
			ComputeShader,
			Parameters,
			FIntVector(FMath::DivideAndRoundUp(TotalCells, 64), 1, 1));

		return Outputs;
	}
}
