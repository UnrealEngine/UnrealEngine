// Copyright Epic Games, Inc. All Rights Reserved.

#include "IREEDriverRDGShadersAddCrossCS.h"

namespace UE::IREEDriverRDGShaders::Internal
{

	void FAddCrossCS::ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& InParameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(InParameters, OutEnvironment);
	}

	bool FAddCrossCS::ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return true;
	}

	IMPLEMENT_GLOBAL_SHADER(FAddCrossCS, "/IREEDriverRDGShaders/NNERuntimeIREEAdd_Cross.usf", "main", SF_Compute);

} // UE::NNEDenoiser::Private