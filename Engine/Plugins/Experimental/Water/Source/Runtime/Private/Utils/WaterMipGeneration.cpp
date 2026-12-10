// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Utils/WaterMipGeneration.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "GenerateMips.h"
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIStaticStates.h"

/** Generates up to four consecutive mip levels of one texture in a single compute dispatch. */
class FWaterMipGenerationCS : public FGlobalShader
{
public:
	DECLARE_GLOBAL_SHADER(FWaterMipGenerationCS);
	SHADER_USE_PARAMETER_STRUCT(FWaterMipGenerationCS, FGlobalShader);

	static constexpr int32 MaxMipsPerPass = 4;
	static constexpr int32 MaxTexturesPerPass = 8;
	class FMipCount : SHADER_PERMUTATION_RANGE_INT("MIP_COUNT", 1, MaxMipsPerPass);
	using FPermutationDomain = TShaderPermutationDomain<FMipCount>;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters) { return !IsOpenGLPlatform(Parameters.Platform); }

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(FVector2f, TexelSize)
		SHADER_PARAMETER(FIntPoint, OutputSize)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D, MipInSRV)
		SHADER_PARAMETER_RDG_TEXTURE_UAV_ARRAY(RWTexture2D, MipOutUAV, [MaxMipsPerPass])
		SHADER_PARAMETER_SAMPLER(SamplerState, MipSampler)
	END_SHADER_PARAMETER_STRUCT()
};

IMPLEMENT_GLOBAL_SHADER(FWaterMipGenerationCS, "/Plugin/Water/Private/WaterMipGeneration.usf", "MainCS", SF_Compute);

/** Resources for independent texture dispatches grouped into one RDG pass. */
BEGIN_SHADER_PARAMETER_STRUCT(FWaterMipPassParameters, )
	SHADER_PARAMETER_STRUCT_ARRAY(FWaterMipGenerationCS::FParameters, Textures, [FWaterMipGenerationCS::MaxTexturesPerPass])
END_SHADER_PARAMETER_STRUCT()

/** Generate matching textures together, with an RDG dependency between each group of up to four mip levels. */
static void GenerateMipBatch(FRDGBuilder& GraphBuilder, TConstArrayView<FRDGTextureRef> Textures)
{
	check(Textures.Num() <= FWaterMipGenerationCS::MaxTexturesPerPass);

	TArray<FRDGTextureRef, TInlineAllocator<FWaterMipGenerationCS::MaxTexturesPerPass>> ActiveTextures;
	for (FRDGTextureRef Texture : Textures)
	{
		// Ignore textures without mip work, including disabled-input dummies.
		if (Texture->Desc.NumMips > 1)
		{
			ActiveTextures.Add(Texture);
		}
	}

	if (ActiveTextures.IsEmpty())
	{
		return;
	}

	const FRDGTextureDesc& Desc = ActiveTextures[0]->Desc;
	for (FRDGTextureRef Texture : ActiveTextures)
	{
		check(Texture->Desc.Dimension == ETextureDimension::Texture2D && Texture->Desc.Format == PF_FloatRGBA);
		check(EnumHasAnyFlags(Texture->Desc.Flags, TexCreate_UAV));
		check(Texture->Desc.Extent == Desc.Extent && Texture->Desc.NumMips == Desc.NumMips);
	}

	check(Desc.Extent.X == Desc.Extent.Y && FMath::IsPowerOfTwo(Desc.Extent.X));

	const int32 NumTextures = ActiveTextures.Num();
	for (int32 MipLevel = 1; MipLevel < Desc.NumMips; MipLevel += FWaterMipGenerationCS::MaxMipsPerPass)
	{
		const int32 MipCount = FMath::Min(FWaterMipGenerationCS::MaxMipsPerPass, Desc.NumMips - MipLevel);
		const int32 MipSize = FMath::Max(Desc.Extent.X >> MipLevel, 1);

		FWaterMipGenerationCS::FPermutationDomain Permutation;
		Permutation.Set<FWaterMipGenerationCS::FMipCount>(MipCount);
		TShaderMapRef<FWaterMipGenerationCS> Shader(GetGlobalShaderMap(GMaxRHIShaderPlatform), Permutation);

		FWaterMipPassParameters* PassParameters = GraphBuilder.AllocParameters<FWaterMipPassParameters>();
		for (int32 TextureIndex = 0; TextureIndex < NumTextures; ++TextureIndex)
		{
			FRDGTextureRef Texture = ActiveTextures[TextureIndex];
			FWaterMipGenerationCS::FParameters& Parameters = PassParameters->Textures[TextureIndex];
			Parameters.TexelSize = FVector2f(1.0f / MipSize, 1.0f / MipSize);
			Parameters.OutputSize = FIntPoint(MipSize, MipSize);
			Parameters.MipInSRV = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateForMipLevel(Texture, MipLevel - 1));
			Parameters.MipSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();

			for (int32 OutputIndex = 0; OutputIndex < MipCount; ++OutputIndex)
			{
				Parameters.MipOutUAV[OutputIndex] = GraphBuilder.CreateUAV(FRDGTextureUAVDesc(Texture, MipLevel + OutputIndex));
			}

			ClearUnusedGraphResources(Shader, &Parameters);
		}

		const FIntVector GroupCount = FComputeShaderUtils::GetGroupCount(FIntPoint(MipSize, MipSize), FComputeShaderUtils::kGolden2DGroupSize);

		// RDG synchronizes batches; each independent texture dispatch reduces up to four levels entirely within its threadgroups.
		GraphBuilder.AddPass(RDG_EVENT_NAME("Water.Mips FirstLevel=%d Levels=%d Textures=%d", MipLevel, MipCount, NumTextures),
			PassParameters, ERDGPassFlags::Compute,
			[PassParameters, Shader, GroupCount, NumTextures](FRDGAsyncTask, FRHIComputeCommandList& RHICmdList)
		{
			for (int32 TextureIndex = 0; TextureIndex < NumTextures; ++TextureIndex)
			{
				FComputeShaderUtils::Dispatch(RHICmdList, Shader, PassParameters->Textures[TextureIndex], GroupCount);
			}
		});
	}
}

void WaterMipGeneration::Generate(FRDGBuilder& GraphBuilder, TConstArrayView<FRDGTextureRef> Textures)
{
	if (RHIGetInterfaceType() == ERHIInterfaceType::OpenGL || !FGenerateMips::WillFormatSupportCompute(PF_FloatRGBA))
	{
		for (FRDGTextureRef Texture : Textures)
		{
			if (Texture->Desc.NumMips > 1)
			{
				FGenerateMips::Execute(GraphBuilder, GMaxRHIShaderPlatform, Texture, TStaticSamplerState<SF_Bilinear>::GetRHI());
			}
		}

		return;
	}

	for (int32 FirstTexture = 0; FirstTexture < Textures.Num(); FirstTexture += FWaterMipGenerationCS::MaxTexturesPerPass)
	{
		GenerateMipBatch(GraphBuilder, Textures.Slice(FirstTexture, FMath::Min(FWaterMipGenerationCS::MaxTexturesPerPass, Textures.Num() - FirstTexture)));
	}
}
