// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGPositionMask.h"

#include "GlobalShader.h"
#include "Math/Vector.h"
#include "PixelShaderUtils.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"

DEFINE_LOG_CATEGORY_STATIC(LogPCGPositionMask, Log, All);

namespace UE::MeshPartition::PCGPositionMask
{
	class FPCGPositionMaskCS : public FGlobalShader
	{
		DECLARE_GLOBAL_SHADER(FPCGPositionMaskCS);
		SHADER_USE_PARAMETER_STRUCT(FPCGPositionMaskCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D, PositionTexture)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, OutputMask)
			SHADER_PARAMETER(FMatrix44f, LocalToWorld)
			SHADER_PARAMETER(FVector3f, BoundsMin)
			SHADER_PARAMETER(FVector3f, BoundsMax)
			SHADER_PARAMETER(float, TexelSize)
			SHADER_PARAMETER(FIntPoint, Resolution)
			SHADER_PARAMETER(FIntPoint, PositionResolution)
		END_SHADER_PARAMETER_STRUCT()

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), 8);
		}
	};
}

IMPLEMENT_GLOBAL_SHADER(UE::MeshPartition::PCGPositionMask::FPCGPositionMaskCS, "/PCGMeshPartitionInteropShaders/PCGPositionMask.usf", "MainCS", SF_Compute);

namespace UE::MeshPartition::PCGPositionMask
{
	bool AddPositionMaskPass(
		FRDGBuilder& GraphBuilder,
		FRDGTextureRef PositionTexture,
		FRDGTextureRef OutputMaskTexture,
		const FMatrix44f& LocalToWorld,
		const FVector3f& BoundsMin,
		const FVector3f& BoundsMax,
		float TexelSize)
	{
		if (!PositionTexture)
		{
			UE_LOGF(LogPCGPositionMask, Error, "PCGPositionMask::AddPositionMaskPass: PositionTexture is null.");
			return false;
		}

		if (!OutputMaskTexture)
		{
			UE_LOGF(LogPCGPositionMask, Error, "PCGPositionMask::AddPositionMaskPass: OutputMaskTexture is null.");
			return false;
		}

		// The mask can be padded to a different resolution than the position texture; the shader maps between them by UV.
		const FIntPoint MaskResolution(OutputMaskTexture->Desc.Extent.X, OutputMaskTexture->Desc.Extent.Y);
		const FIntPoint PositionResolution(PositionTexture->Desc.Extent.X, PositionTexture->Desc.Extent.Y);

		FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
		TShaderMapRef<FPCGPositionMaskCS> ComputeShader(ShaderMap);

		FPCGPositionMaskCS::FParameters* Parameters = GraphBuilder.AllocParameters<FPCGPositionMaskCS::FParameters>();
		Parameters->PositionTexture = PositionTexture;
		Parameters->OutputMask = GraphBuilder.CreateUAV(OutputMaskTexture);
		Parameters->LocalToWorld = LocalToWorld;
		Parameters->BoundsMin = BoundsMin;
		Parameters->BoundsMax = BoundsMax;
		Parameters->TexelSize = TexelSize;
		Parameters->Resolution = MaskResolution;
		Parameters->PositionResolution = PositionResolution;

		const FIntVector GroupCount(
			FMath::DivideAndRoundUp(MaskResolution.X, 8),
			FMath::DivideAndRoundUp(MaskResolution.Y, 8),
			1);

		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("PCGPositionMask"),
			ComputeShader,
			Parameters,
			GroupCount);

		return true;
	}
}
