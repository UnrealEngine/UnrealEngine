// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/CharacterTattooBuilderThumbnailPasses.h"

#include "CharacterEditToolsShaderPaths.h"
#include "TattooBuilder/CharacterTattooBuilderShaderSupport.h"

// RenderCore
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"

// RHI
#include "DataDrivenShaderPlatformInfo.h"
#include "RHI.h"
#include "RHIGlobals.h"

namespace UE::CharacterEditTools::Shaders
{
	namespace ThumbnailPasses
	{
		static constexpr int32 ThreadGroupSize = 8;
	}

	/** Box downsample into a letterboxed square (ThumbnailCS.usf, MainCS). */
	class FCharacterTattooThumbnailCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooThumbnailCS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooThumbnailCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D<float4>, Source)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWTarget)
			SHADER_PARAMETER(FUintVector2, SourceSize)
			SHADER_PARAMETER(FUintVector2, TargetSize)
			SHADER_PARAMETER(FUintVector2, ContentMin)
			SHADER_PARAMETER(FUintVector2, ContentSize)
			SHADER_PARAMETER(uint32, DecodeSRGB)
			SHADER_PARAMETER(uint32, EncodeSRGB)
			SHADER_PARAMETER(uint32, SingleChannel)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
		}

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThumbnailPasses::ThreadGroupSize);
		}
	};

	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooThumbnailCS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "ThumbnailCS.usf", "MainCS", SF_Compute);

	bool IsTattooThumbnailShadersAvailable()
	{
		if (!Private::CanRunTattooShaders())
		{
			return false;
		}
		// HasShader, not TShaderMapRef: the latter asserts when a shader is missing.
		const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
		return ShaderMap && ShaderMap->HasShader(&FCharacterTattooThumbnailCS::GetStaticType(), /*PermutationId*/ 0);
	}

	void AddTattooThumbnailDownsamplePass(FRDGBuilder& GraphBuilder, FRDGTextureRef InSource, bool bInSourceSRGB, FRDGTextureRef InTarget)
	{
		check(InSource && InTarget);
		const FIntPoint SourceExtent = InSource->Desc.Extent;
		const FIntPoint TargetExtent = InTarget->Desc.Extent;
		if (SourceExtent.X <= 0 || SourceExtent.Y <= 0 || TargetExtent.X <= 0 || TargetExtent.Y <= 0)
		{
			return;
		}

		// Letterbox: fit the source aspect inside the target, centred (the CPU path uses the same rule).
		const double Fit = FMath::Min(double(TargetExtent.X) / SourceExtent.X, double(TargetExtent.Y) / SourceExtent.Y);
		const FIntPoint ContentSize(FMath::Clamp(FMath::RoundToInt32(SourceExtent.X * Fit), 1, TargetExtent.X),
			FMath::Clamp(FMath::RoundToInt32(SourceExtent.Y * Fit), 1, TargetExtent.Y));
		const FIntPoint ContentMin((TargetExtent.X - ContentSize.X) / 2, (TargetExtent.Y - ContentSize.Y) / 2);

		// An sRGB or non-UAV target is written through a linear UAV texture of the same format, then copied (raw bytes keep the encoding).
		const bool bTargetSRGB = EnumHasAnyFlags(InTarget->Desc.Flags, TexCreate_SRGB);
		const bool bDirect = !bTargetSRGB && EnumHasAnyFlags(InTarget->Desc.Flags, TexCreate_UAV);
		checkf(RHIIsTypedUAVStoreSupported(InTarget->Desc.Format), TEXT("TattooThumbnail: the target format %s has no typed UAV store."),
			GPixelFormats[InTarget->Desc.Format].Name);
		FRDGTextureRef Output = InTarget;
		if (!bDirect)
		{
			const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(TargetExtent, InTarget->Desc.Format, FClearValueBinding::Transparent,
				TexCreate_ShaderResource | TexCreate_UAV);
			Output = GraphBuilder.CreateTexture(Desc, TEXT("TattooBuilder.Thumbnail"));
		}

		FCharacterTattooThumbnailCS::FParameters* Parameters = GraphBuilder.AllocParameters<FCharacterTattooThumbnailCS::FParameters>();
		Parameters->Source = GraphBuilder.CreateSRV(FRDGTextureSRVDesc(InSource));
		Parameters->RWTarget = GraphBuilder.CreateUAV(Output);
		Parameters->SourceSize = FUintVector2(SourceExtent.X, SourceExtent.Y);
		Parameters->TargetSize = FUintVector2(TargetExtent.X, TargetExtent.Y);
		Parameters->ContentMin = FUintVector2(ContentMin.X, ContentMin.Y);
		Parameters->ContentSize = FUintVector2(ContentSize.X, ContentSize.Y);
		// The SRV of an sRGB texture decodes already; sRGB content in a linear texture is decoded in the shader.
		Parameters->DecodeSRGB = bInSourceSRGB && !EnumHasAnyFlags(InSource->Desc.Flags, TexCreate_SRGB) ? 1u : 0u;
		Parameters->EncodeSRGB = bTargetSRGB ? 1u : 0u;
		// A single-channel view returns (r, 0, 0, 1): grey artwork would turn red.
		Parameters->SingleChannel = GPixelFormats[InSource->Desc.Format].NumComponents == 1 ? 1u : 0u;

		const TShaderMapRef<FCharacterTattooThumbnailCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TattooThumbnail %dx%d -> %dx%d", SourceExtent.X, SourceExtent.Y, TargetExtent.X, TargetExtent.Y),
			ComputeShader, Parameters, FComputeShaderUtils::GetGroupCount(TargetExtent, ThumbnailPasses::ThreadGroupSize));

		if (Output != InTarget)
		{
			AddCopyTexturePass(GraphBuilder, Output, InTarget);
		}
	}
}
