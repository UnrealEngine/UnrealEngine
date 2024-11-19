// Copyright Epic Games, Inc. All Rights Reserved.

#include "IREEDriverRDGShadersAddCS.h"

namespace UE::IREEDriverRDGShaders::Internal
{

	void FAddCS::ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& InParameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FGlobalShader::ModifyCompilationEnvironment(InParameters, OutEnvironment);
	}

	bool FAddCS::ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return true;
	}

	IMPLEMENT_GLOBAL_SHADER(FAddCS, "/IREEDriverRDGShaders/NNERuntimeIREEAdd.usf", "Add", SF_Compute);

} // UE::NNEDenoiser::Private