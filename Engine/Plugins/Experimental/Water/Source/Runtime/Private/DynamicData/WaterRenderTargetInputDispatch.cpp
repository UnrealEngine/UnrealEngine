// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DynamicData/WaterRenderTargetInputDispatch.h"

#include "GlobalShader.h"
#include "PixelFormat.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"

FWaterRenderTargetTileParameters MakeWaterRenderTargetTileParameters(FRDGBuilder& GraphBuilder, const FWaterRenderTargetInputDispatchData& Input)
{
	FWaterRenderTargetTileParameters Parameters;
	Parameters.GenerateArgs = Input.GenerateArgs;
	Parameters.TileDispatchArgs = GraphBuilder.CreateSRV(Input.GenerateArgs, PF_R32_UINT);
	Parameters.TileIndices = GraphBuilder.CreateSRV(Input.TileIndices, PF_R32_UINT);
	Parameters.TexelMin = Input.TexelRect.Min;
	Parameters.TexelMax = Input.TexelRect.Max;
	Parameters.SliceIndex = Input.SliceIndex;
	Parameters.Resolution = Input.Resolution;

	return Parameters;
}

class FWaterRenderTargetCopyToScratchCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FWaterRenderTargetCopyToScratchCS);
	SHADER_USE_PARAMETER_STRUCT(FWaterRenderTargetCopyToScratchCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(FWaterRenderTargetTileParameters, Tiles)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2DArray<float>, SourceTexture)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float>, OutSourceTiles)
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FWaterRenderTargetCopyToScratchCS, "/Plugin/Water/Private/DynamicData/WaterRenderTargetCopyToScratch.usf", "MainCS", SF_Compute);

FRDGBufferSRVRef AddWaterRenderTargetCopyToScratchPass(FRDGBuilder& GraphBuilder, const FWaterRenderTargetInputDispatchData& Input)
{
	const EPixelFormat Format = Input.OutputUAV->GetParent()->Desc.Format;
	checkf(Format == PF_R8 || Format == PF_R16F || Format == PF_R32_FLOAT, TEXT("Copy-to-scratch supports scalar float/UNORM render targets only."));

	// Read after preceding inputs so the scratch buffer contains their results, including on formats without typed UAV loads.
	FRDGBufferRef SourceTiles = GraphBuilder.CreateBuffer(
		FRDGBufferDesc::CreateBufferDesc(sizeof(float), Input.TileCapacity * 64), TEXT("WaterRenderTarget.SourceTiles"));

	FWaterRenderTargetCopyToScratchCS::FParameters* Parameters = GraphBuilder.AllocParameters<FWaterRenderTargetCopyToScratchCS::FParameters>();
	Parameters->Tiles = MakeWaterRenderTargetTileParameters(GraphBuilder, Input);
	Parameters->SourceTexture = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::Create(Input.OutputUAV->GetParent()));
	Parameters->OutSourceTiles = GraphBuilder.CreateUAV(SourceTiles, PF_R32_FLOAT);

	TShaderMapRef<FWaterRenderTargetCopyToScratchCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("WaterRenderTargetCopyToScratch"), Shader, Parameters, Input.GenerateArgs, 0);

	return GraphBuilder.CreateSRV(SourceTiles, PF_R32_FLOAT);
}
