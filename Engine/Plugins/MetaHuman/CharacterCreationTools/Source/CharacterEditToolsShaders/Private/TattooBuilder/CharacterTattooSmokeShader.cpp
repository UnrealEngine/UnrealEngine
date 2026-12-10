// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/CharacterTattooSmokeShader.h"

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
	/** Fills a texture with a horizontal blend between two colours (SmokeCS.usf). */
	class FCharacterTattooSmokeCS : public FGlobalShader
	{
	public:
		DECLARE_GLOBAL_SHADER(FCharacterTattooSmokeCS);
		SHADER_USE_PARAMETER_STRUCT(FCharacterTattooSmokeCS, FGlobalShader);

		static constexpr int32 ThreadGroupSize = 8;

		BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
			SHADER_PARAMETER(FVector4f, LeftColor)
			SHADER_PARAMETER(FVector4f, RightColor)
			SHADER_PARAMETER(FIntPoint, OutputSize)
			SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, OutputTexture)
		END_SHADER_PARAMETER_STRUCT()

		static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
		{
			return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
		}

		static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
		{
			FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
			OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
		}
	};

	IMPLEMENT_GLOBAL_SHADER(FCharacterTattooSmokeCS, CHARACTER_TATTOO_BUILDER_SHADER_DIR "SmokeCS.usf", "MainCS", SF_Compute);

	void AddTattooSmokePass(FRDGBuilder& GraphBuilder, FRDGTextureRef OutputTexture, const FTattooSmokeParameters& InParameters)
	{
		check(OutputTexture);

		const FIntPoint OutputSize = OutputTexture->Desc.Extent;
		const TShaderMapRef<FCharacterTattooSmokeCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));

		FCharacterTattooSmokeCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FCharacterTattooSmokeCS::FParameters>();
		PassParameters->LeftColor = FVector4f(InParameters.LeftColor);
		PassParameters->RightColor = FVector4f(InParameters.RightColor);
		PassParameters->OutputSize = OutputSize;
		PassParameters->OutputTexture = GraphBuilder.CreateUAV(OutputTexture);

		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("CharacterTattooSmoke %dx%d", OutputSize.X, OutputSize.Y),
			ComputeShader,
			PassParameters,
			FComputeShaderUtils::GetGroupCount(OutputSize, FCharacterTattooSmokeCS::ThreadGroupSize));
	}

	bool IsTattooSmokeShaderAvailable()
	{
		// The null RHI has no compiled global shaders; TShaderMapRef would assert on the missing shader, so ask the map instead.
		if (!Private::CanRunTattooShaders())
		{
			return false;
		}
		const FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIShaderPlatform);
		return ShaderMap && ShaderMap->HasShader(&FCharacterTattooSmokeCS::GetStaticType(), /*PermutationId*/ 0);
	}
}
