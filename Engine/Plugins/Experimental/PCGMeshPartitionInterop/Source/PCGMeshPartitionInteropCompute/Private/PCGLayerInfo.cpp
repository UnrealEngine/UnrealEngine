// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGLayerInfo.h"

#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"

DEFINE_LOG_CATEGORY_STATIC(LogPCGLayerInfo, Log, All);

namespace UE::MeshPartition::PCGLayerInfo
{
	class FPCGLayerInfoCS : public FGlobalShader
	{
		DECLARE_GLOBAL_SHADER(FPCGLayerInfoCS);
		SHADER_USE_PARAMETER_STRUCT(FPCGLayerInfoCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE(Texture2DArray, MaskTexture)
			SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, LayerData)
			SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, TexelSizeBuffer)
			SHADER_PARAMETER_RDG_BUFFER_SRV(ByteAddressBuffer, NumTilesBuffer)
			SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, OutLayerInfo)
			SHADER_PARAMETER_RDG_BUFFER_UAV(RWByteAddressBuffer, OutTotalMaxNumCells)
			SHADER_PARAMETER(int32, NumSlices)
			SHADER_PARAMETER(uint32, NumLayerDataValues)
			SHADER_PARAMETER(int32, NumMaskMips)
			SHADER_PARAMETER(FIntPoint, UnpaddedResolution)
			SHADER_PARAMETER(int32, DebugLayerIndex)
		END_SHADER_PARAMETER_STRUCT()

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), 64);
		}
	};
}

IMPLEMENT_GLOBAL_SHADER(UE::MeshPartition::PCGLayerInfo::FPCGLayerInfoCS, "/PCGMeshPartitionInteropShaders/PCGLayerInfo.usf", "MainCS", SF_Compute);

namespace UE::MeshPartition::PCGLayerInfo
{
	FLayerInfoOutputs AddLayerInfoPass(FRDGBuilder& GraphBuilder, FRDGTextureRef MaskTexture, FRDGBufferRef LayerDataBuffer, FRDGBufferRef TexelSizeBuffer, FRDGBufferRef NumTilesBuffer, FIntPoint UnpaddedResolution, int32 DebugLayerIndex)
	{
		FLayerInfoOutputs Outputs;

		if (!MaskTexture || !LayerDataBuffer || !TexelSizeBuffer || !NumTilesBuffer
			|| TexelSizeBuffer->Desc.GetSize() < sizeof(uint32) || NumTilesBuffer->Desc.GetSize() < sizeof(uint32))
		{
			UE_LOGF(LogPCGLayerInfo, Error, "PCGLayerInfo::AddLayerInfoPass: null or undersized input resource.");
			return Outputs;
		}

		const int32 NumSlices = MaskTexture->Desc.ArraySize;

		if (DebugLayerIndex >= NumSlices)
		{
			DebugLayerIndex = -1;
		}

		const uint32 NumLayerDataValues = LayerDataBuffer->Desc.GetSize() / sizeof(uint32);
		if (NumLayerDataValues < static_cast<uint32>(NumSlices))
		{
			UE_LOGF(LogPCGLayerInfo, Verbose, "PCGLayerInfo: LayerData has %u value(s) but the mask has %d slice(s); the missing layers will read zero density and be marked empty.", NumLayerDataValues, NumSlices);
		}

		// Byte-address so downstream raw buffer data interfaces can create views on it directly; SourceCopy for GPU->CPU readback.
		FRDGBufferDesc LayerInfoDesc = FRDGBufferDesc::CreateByteAddressDesc(NumSlices * 2 * sizeof(uint32));
		LayerInfoDesc.Usage |= BUF_SourceCopy;
		Outputs.LayerInfo = GraphBuilder.CreateBuffer(LayerInfoDesc, TEXT("PCGLayerInfo.LayerInfo"));

		FRDGBufferDesc TotalDesc = FRDGBufferDesc::CreateByteAddressDesc(sizeof(uint32));
		TotalDesc.Usage |= BUF_SourceCopy;
		Outputs.TotalMaxNumCells = GraphBuilder.CreateBuffer(TotalDesc, TEXT("PCGLayerInfo.TotalMaxNumCells"));

		// Zero the accumulator; the shader atomically adds per-layer cell counts into it.
		const uint32 InitialTotal[1] = { 0 };
		GraphBuilder.QueueBufferUpload(Outputs.TotalMaxNumCells, InitialTotal, sizeof(InitialTotal));

		FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
		TShaderMapRef<FPCGLayerInfoCS> ComputeShader(ShaderMap);

		FPCGLayerInfoCS::FParameters* Parameters = GraphBuilder.AllocParameters<FPCGLayerInfoCS::FParameters>();
		Parameters->MaskTexture = MaskTexture;
		Parameters->LayerData = GraphBuilder.CreateSRV(LayerDataBuffer);
		Parameters->TexelSizeBuffer = GraphBuilder.CreateSRV(TexelSizeBuffer);
		Parameters->NumTilesBuffer = GraphBuilder.CreateSRV(NumTilesBuffer);
		Parameters->OutLayerInfo = GraphBuilder.CreateUAV(Outputs.LayerInfo);
		Parameters->OutTotalMaxNumCells = GraphBuilder.CreateUAV(Outputs.TotalMaxNumCells);
		Parameters->NumSlices = NumSlices;
		Parameters->NumLayerDataValues = NumLayerDataValues;
		Parameters->NumMaskMips = MaskTexture->Desc.NumMips;
		Parameters->UnpaddedResolution = UnpaddedResolution;
		Parameters->DebugLayerIndex = DebugLayerIndex;

		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("PCGLayerInfo(%d layers)", NumSlices),
			ComputeShader,
			Parameters,
			FIntVector(FMath::DivideAndRoundUp(NumSlices, 64), 1, 1));

		return Outputs;
	}
}
