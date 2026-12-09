// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGCollectMaskTiles.h"

#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"

DEFINE_LOG_CATEGORY_STATIC(LogPCGCollectMaskTiles, Log, All);

namespace UE::MeshPartition::PCGCollectMaskTiles
{
	class FPCGCollectMaskTilesCS : public FGlobalShader
	{
		DECLARE_GLOBAL_SHADER(FPCGCollectMaskTilesCS);
		SHADER_USE_PARAMETER_STRUCT(FPCGCollectMaskTilesCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D, MaskTexture)
			SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, OutTileCoords)
			SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, OutTileCount)
			SHADER_PARAMETER(uint32, MipLevel)
			SHADER_PARAMETER(FIntPoint, MipResolution)
		END_SHADER_PARAMETER_STRUCT()

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), 8);
		}
	};
}

IMPLEMENT_GLOBAL_SHADER(UE::MeshPartition::PCGCollectMaskTiles::FPCGCollectMaskTilesCS, "/PCGMeshPartitionInteropShaders/PCGCollectMaskTiles.usf", "MainCS", SF_Compute);

namespace UE::MeshPartition::PCGCollectMaskTiles
{
	FCollectMaskTilesOutputs AddCollectMaskTilesPass(FRDGBuilder& GraphBuilder, FRDGTextureRef MaskTexture, uint32 MipLevel)
	{
		FCollectMaskTilesOutputs Outputs;

		if (!MaskTexture)
		{
			UE_LOGF(LogPCGCollectMaskTiles, Error, "PCGCollectMaskTiles::AddCollectMaskTilesPass: MaskTexture is null.");
			return Outputs;
		}

		const FRDGTextureDesc& Desc = MaskTexture->Desc;
		const uint32 ClampedMipLevel = FMath::Min<uint32>(MipLevel, Desc.NumMips - 1);
		if (ClampedMipLevel != MipLevel)
		{
			UE_LOGF(LogPCGCollectMaskTiles, Warning, "PCGCollectMaskTiles::AddCollectMaskTilesPass: requested mip %u but texture has %d mips; using mip %u.", MipLevel, Desc.NumMips, ClampedMipLevel);
		}

		const FIntPoint MipResolution(FMath::Max(1, Desc.Extent.X >> ClampedMipLevel), FMath::Max(1, Desc.Extent.Y >> ClampedMipLevel));
		const int32 MaxTiles = MipResolution.X * MipResolution.Y;

		// Byte-address so downstream raw buffer data interfaces can create views on it directly; SourceCopy for GPU->CPU readback.
		FRDGBufferDesc TileCoordsDesc = FRDGBufferDesc::CreateByteAddressDesc(MaxTiles * sizeof(FIntPoint));
		TileCoordsDesc.Usage |= BUF_SourceCopy;
		Outputs.TileCoords = GraphBuilder.CreateBuffer(TileCoordsDesc, TEXT("PCGCollectMaskTiles.TileCoords"));
		Outputs.TileCount = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDispatchIndirectParameters>(), TEXT("PCGCollectMaskTiles.TileCount"));

		// Y and Z group counts are pre-set to 1 so the buffer is directly usable as indirect dispatch args; the shader accumulates into element 0.
		const uint32 InitialCount[3] = { 0, 1, 1 };
		GraphBuilder.QueueBufferUpload(Outputs.TileCount, InitialCount, sizeof(InitialCount));

		FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
		TShaderMapRef<FPCGCollectMaskTilesCS> ComputeShader(ShaderMap);

		FPCGCollectMaskTilesCS::FParameters* Parameters = GraphBuilder.AllocParameters<FPCGCollectMaskTilesCS::FParameters>();
		Parameters->MaskTexture = MaskTexture;
		Parameters->OutTileCoords = GraphBuilder.CreateUAV(Outputs.TileCoords);
		Parameters->OutTileCount = GraphBuilder.CreateUAV(Outputs.TileCount, PF_R32_UINT);
		Parameters->MipLevel = ClampedMipLevel;
		Parameters->MipResolution = MipResolution;

		const FIntVector GroupCount(
			FMath::DivideAndRoundUp(MipResolution.X, 8),
			FMath::DivideAndRoundUp(MipResolution.Y, 8),
			1);

		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("PCGCollectMaskTiles(Mip=%u)", ClampedMipLevel),
			ComputeShader,
			Parameters,
			GroupCount);

		return Outputs;
	}
}
