// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Materials/MIR/MIRCommon.h"

#if WITH_EDITOR

// Used to translate a generated Material MIR module into the material HLSL shader.
struct FMaterialIRToHLSLTranslation
{
	// HLSL stores vertex interpolators in at most sixteen float2 pages.
	static constexpr int32 NumVertexInterpolatorSlotsPerPage = 2;
	static constexpr int32 MaxNumVertexInterpolatorPages = 16;
	static_assert(NumVertexInterpolatorSlotsPerPage == 2, "Material HLSL vertex interpolator pages must match float2 TexCoords.");

	// The Material IR module, which contains the intermediate representation of the material graph.
	const MIR::FModule* Module{};

	// The material being translated.
	const FMaterial* Material{};
	
	// The set of static parameters assignements.
	const FStaticParameterSet* StaticParameters{};
	
	// The translation target platform.
	const ITargetPlatform* TargetPlatform{};

	// Optional destination for LWC usage stats.
	class FMaterialCompilationOutput* LWCUsageOutput{};

	// Executes the translation process, filling the material shader template parameters in OutShaderParameters and configuring OutEnvironment for shader compilation.
	// After this call, interpolate the MaterialTemplate shader with the list of parameters to get the final HLSL shader.
	void Run(TMap<FString, FString>& OutShaderParameters, FShaderCompilerEnvironment& OutEnvironment);
};

// Returns the HLSL name of the material uniform buffer for the given shader stage.
inline const TCHAR* GetMaterialUBName(MIR::EStage Stage)
{
	return Stage == MIR::Stage_Vertex ? TEXT("__Material_UB_VS__") : TEXT("__Material_UB__");
}

#endif // #if WITH_EDITOR
