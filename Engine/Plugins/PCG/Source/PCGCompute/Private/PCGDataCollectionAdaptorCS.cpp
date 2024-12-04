// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGDataCollectionAdaptorCS.h"

void FPCGDataCollectionAdaptorCS::ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
{
	FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

	OutEnvironment.SetDefine(TEXT("NUM_THREADS_PER_GROUP"), NumThreadsPerGroup);
}

IMPLEMENT_GLOBAL_SHADER(FPCGDataCollectionAdaptorCS, "/PCGComputeShaders/PCGDataCollectionAdaptor.usf", "MainCS", SF_Compute);
