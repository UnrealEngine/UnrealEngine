// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGGrassMask.h"

#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"

DEFINE_LOG_CATEGORY_STATIC(LogPCGGrassMask, Log, All);

namespace UE::MeshPartition::PCGGrassMask
{
	class FPCGGrassMaskSparseCS : public FGlobalShader
	{
		DECLARE_GLOBAL_SHADER(FPCGGrassMaskSparseCS);
		SHADER_USE_PARAMETER_STRUCT(FPCGGrassMaskSparseCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray, GrassMapsTexture)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D, PositionMaskTexture)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2DArray<float>, OutputMask)
			SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, TileCoords)
			SHADER_PARAMETER(FIntPoint, Resolution)
			SHADER_PARAMETER(int32, NumSlices)
			RDG_BUFFER_ACCESS(IndirectArgsBuffer, ERHIAccess::IndirectArgs)
		END_SHADER_PARAMETER_STRUCT()

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), 8);
		}
	};
}

IMPLEMENT_GLOBAL_SHADER(UE::MeshPartition::PCGGrassMask::FPCGGrassMaskSparseCS, "/PCGMeshPartitionInteropShaders/PCGGrassMask.usf", "MainSparseCS", SF_Compute);

namespace UE::MeshPartition::PCGGrassMask
{
	bool AddGrassMaskSparsePass(FRDGBuilder& GraphBuilder, FRDGTextureRef GrassMapsTexture, FRDGTextureRef PositionMaskTexture, FRDGTextureRef OutputMaskTexture, FRDGBufferRef TileCoordsBuffer, FRDGBufferRef NumTilesBuffer)
	{
		if (!GrassMapsTexture || !PositionMaskTexture || !OutputMaskTexture || !TileCoordsBuffer || !NumTilesBuffer)
		{
			UE_LOGF(LogPCGGrassMask, Error, "PCGGrassMask::AddGrassMaskSparsePass: null input or output resource.");
			return false;
		}

		const FRDGTextureDesc& OutputDesc = OutputMaskTexture->Desc;
		const FIntPoint Resolution(OutputDesc.Extent.X, OutputDesc.Extent.Y);
		const int32 NumSlices = OutputDesc.ArraySize;

		// Compose indirect args { NumTiles, NumSlices, 1 }: upload Y/Z, copy the GPU-side tile count into X.
		FRDGBufferRef IndirectArgs = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateIndirectDesc<FRHIDispatchIndirectParameters>(), TEXT("PCGGrassMask.IndirectArgs"));
		const uint32 InitialArgs[3] = { 0, static_cast<uint32>(NumSlices), 1 };
		GraphBuilder.QueueBufferUpload(IndirectArgs, InitialArgs, sizeof(InitialArgs));
		AddCopyBufferPass(GraphBuilder, IndirectArgs, /*DstOffset=*/0, NumTilesBuffer, /*SrcOffset=*/0, sizeof(uint32));

		// The sparse dispatch only writes covered tiles, so clear first: uncovered texels must read 0 (no grass).
		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(OutputMaskTexture), FLinearColor::Black);

		FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
		TShaderMapRef<FPCGGrassMaskSparseCS> ComputeShader(ShaderMap);

		FPCGGrassMaskSparseCS::FParameters* Parameters = GraphBuilder.AllocParameters<FPCGGrassMaskSparseCS::FParameters>();
		Parameters->GrassMapsTexture = GrassMapsTexture;
		Parameters->PositionMaskTexture = PositionMaskTexture;
		Parameters->OutputMask = GraphBuilder.CreateUAV(OutputMaskTexture);
		Parameters->TileCoords = GraphBuilder.CreateSRV(TileCoordsBuffer);
		Parameters->Resolution = Resolution;
		Parameters->NumSlices = NumSlices;
		Parameters->IndirectArgsBuffer = IndirectArgs;

		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("PCGGrassMaskSparse(%dx%dx%d)", Resolution.X, Resolution.Y, NumSlices),
			ComputeShader,
			Parameters,
			IndirectArgs,
			/*IndirectArgsOffset=*/0);

		return true;
	}
}
