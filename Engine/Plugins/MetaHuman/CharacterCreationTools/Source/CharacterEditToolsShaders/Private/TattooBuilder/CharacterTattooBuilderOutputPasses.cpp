// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/CharacterTattooBuilderOutputPasses.h"

#include "CharacterEditToolsShaderPaths.h"
#include "TattooBuilder/CharacterTattooBuilderShaderSupport.h"

// RenderCore
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ShaderParameterStruct.h"
#include "ShaderPermutation.h"

// RHI
#include "DataDrivenShaderPlatformInfo.h"
#include "RHI.h"

namespace UE::CharacterEditTools::Shaders
{
	namespace TattooOutputPasses
	{
		static constexpr int32 ThreadGroupSize = 8;

		static bool ShouldCompile(const FGlobalShaderPermutationParameters& InParameters)
		{
			return IsFeatureLevelSupported(InParameters.Platform, ERHIFeatureLevel::SM5);
		}

		static FGlobalShaderMap* GetShaderMap()
		{
			return GetGlobalShaderMap(GMaxRHIShaderPlatform);
		}

		class FBGRADim : SHADER_PERMUTATION_BOOL("OUTPUT_BGRA");
	}

	class FCharacterTattooEncodeCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooEncodeCS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooEncodeCS, FGlobalShader);
		using FPermutationDomain = TShaderPermutationDomain<TattooOutputPasses::FBGRADim>;

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER(FUintVector2, TargetExtent)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, Source)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWOutput)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return TattooOutputPasses::ShouldCompile(Parameters);
		}
		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), TattooOutputPasses::ThreadGroupSize);
			OutEnvironment.SetDefine(TEXT("TATTOO_ENCODE_CS"), 1);
		}
	};

	class FCharacterTattooFillSeedCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooFillSeedCS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooFillSeedCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER(FUintVector2, TargetExtent)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, Source)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, RWFill)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return TattooOutputPasses::ShouldCompile(Parameters);
		}
		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), TattooOutputPasses::ThreadGroupSize);
			OutEnvironment.SetDefine(TEXT("TATTOO_FILL_SEED_CS"), 1);
		}
	};

	class FCharacterTattooDilateColourCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooDilateColourCS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooDilateColourCS, FGlobalShader);

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER(FUintVector2, TargetExtent)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float4>, Source)
			SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, SourceFill)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, RWDest)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float>, RWDestFill)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return TattooOutputPasses::ShouldCompile(Parameters);
		}
		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), TattooOutputPasses::ThreadGroupSize);
			OutEnvironment.SetDefine(TEXT("TATTOO_DILATE_COLOUR_CS"), 1);
		}
	};

	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooEncodeCS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "OutputCS.usf", "MainEncodeCS", SF_Compute);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooFillSeedCS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "OutputCS.usf", "MainFillSeedCS", SF_Compute);
	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooDilateColourCS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "OutputCS.usf", "MainDilateColourCS", SF_Compute);

	FRDGTextureRef AddTattooDilateColourPasses(FRDGBuilder& GraphBuilder, FRDGTextureRef InSource, int32 InNumRings)
	{
		check(InSource);
		if (InNumRings <= 0)
		{
			return InSource;
		}
		const FIntPoint Extent = InSource->Desc.Extent;
		const FIntVector Groups = FComputeShaderUtils::GetGroupCount(Extent, TattooOutputPasses::ThreadGroupSize);
		const ETextureCreateFlags Flags = TexCreate_ShaderResource | TexCreate_UAV;
		FRDGTextureRef Colour[2] = {
			GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Extent, PF_FloatRGBA, FClearValueBinding::None, Flags), TEXT("TattooBuilder.Dilate.Colour0")),
			GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Extent, PF_FloatRGBA, FClearValueBinding::None, Flags), TEXT("TattooBuilder.Dilate.Colour1")) };
		FRDGTextureRef Fill[2] = {
			GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Extent, PF_R8, FClearValueBinding::None, Flags), TEXT("TattooBuilder.Dilate.Fill0")),
			GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(Extent, PF_R8, FClearValueBinding::None, Flags), TEXT("TattooBuilder.Dilate.Fill1")) };

		RDG_EVENT_SCOPE(GraphBuilder, "TattooDilateColour %dx%d x%d", Extent.X, Extent.Y, InNumRings);
		{
			const TShaderMapRef<FCharacterTattooFillSeedCS> ComputeShader(TattooOutputPasses::GetShaderMap());
			FCharacterTattooFillSeedCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooFillSeedCS::FParameters>();
			PassParameters->TargetExtent = FUintVector2(Extent.X, Extent.Y);
			PassParameters->Source = InSource;
			PassParameters->RWFill = GraphBuilder.CreateUAV(Fill[0]);
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TattooFillSeed"), ComputeShader, PassParameters, Groups);
		}
		const TShaderMapRef<FCharacterTattooDilateColourCS> ComputeShader(TattooOutputPasses::GetShaderMap());
		FRDGTextureRef CurrentColour = InSource;
		int32 Current = 0;
		for (int32 Ring = 0; Ring < InNumRings; ++Ring)
		{
			const int32 Next = Ring % 2;
			FCharacterTattooDilateColourCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooDilateColourCS::FParameters>();
			PassParameters->TargetExtent = FUintVector2(Extent.X, Extent.Y);
			PassParameters->Source = CurrentColour;
			PassParameters->SourceFill = Fill[Current];
			PassParameters->RWDest = GraphBuilder.CreateUAV(Colour[Next]);
			PassParameters->RWDestFill = GraphBuilder.CreateUAV(Fill[1 - Current]);
			FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TattooDilateColour ring %d", Ring), ComputeShader, PassParameters, Groups);
			CurrentColour = Colour[Next];
			Current = 1 - Current;
		}
		return CurrentColour;
	}

	void AddTattooEncodeSRGB8Pass(FRDGBuilder& GraphBuilder, FRDGTextureRef InSource, FRDGTextureRef InOutput, bool bInBGRA)
	{
		check(InSource && InOutput);
		const FIntPoint Extent = InOutput->Desc.Extent;
		FCharacterTattooEncodeCS::FPermutationDomain Domain;
		Domain.Set<TattooOutputPasses::FBGRADim>(bInBGRA);
		const TShaderMapRef<FCharacterTattooEncodeCS> ComputeShader(TattooOutputPasses::GetShaderMap(), Domain);
		FCharacterTattooEncodeCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooEncodeCS::FParameters>();
		PassParameters->TargetExtent = FUintVector2(Extent.X, Extent.Y);
		PassParameters->Source = InSource;
		PassParameters->RWOutput = GraphBuilder.CreateUAV(InOutput);
		FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("TattooEncodeSRGB8 %dx%d", Extent.X, Extent.Y), ComputeShader, PassParameters,
			FComputeShaderUtils::GetGroupCount(Extent, TattooOutputPasses::ThreadGroupSize));
	}

	bool IsTattooOutputShadersAvailable()
	{
		// Formats the passes write through UAVs: dilation colour, dilation fill masks, encoded output.
		if (!Private::CanRunTattooShaders()
			|| !RHIIsTypedUAVStoreSupported(PF_FloatRGBA)
			|| !RHIIsTypedUAVStoreSupported(PF_R8)
			|| !RHIIsTypedUAVStoreSupported(PF_R8G8B8A8))
		{
			return false;
		}
		// Read directly: GetGlobalShaderMap() asserts before the global shader map is created.
		// HasShader, not TShaderMapRef: the latter asserts when a shader is missing.
		const FGlobalShaderMap* ShaderMap = GGlobalShaderMap[GMaxRHIShaderPlatform];
		if (!ShaderMap)
		{
			return false;
		}
		for (const bool bBGRA : { false, true })
		{
			FCharacterTattooEncodeCS::FPermutationDomain Domain;
			Domain.Set<TattooOutputPasses::FBGRADim>(bBGRA);
			if (!ShaderMap->HasShader(&FCharacterTattooEncodeCS::GetStaticType(), Domain.ToDimensionValueId()))
			{
				return false;
			}
		}
		return ShaderMap->HasShader(&FCharacterTattooFillSeedCS::GetStaticType(), /*PermutationId*/ 0)
			&& ShaderMap->HasShader(&FCharacterTattooDilateColourCS::GetStaticType(), /*PermutationId*/ 0);
	}
}
