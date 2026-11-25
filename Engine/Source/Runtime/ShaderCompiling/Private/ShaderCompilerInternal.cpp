// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	ShaderCompilerInternal.cpp: Implements FShaderCompileInternalUtilities.
=============================================================================*/

#include "ShaderCompiler/ShaderCompilerInternal.h"
#include "ShaderCompileJobsPrivate.h"


void FShaderCompileInternalUtilities::ExecuteShaderCompileJob(FShaderCommonCompileJob& Job)
{
	FShaderCompileJobUtilities::ExecuteShaderCompileJob(Job);
}

void FShaderCompileInternalUtilities::EnableDumpDebugInfoForRetry(FShaderCommonCompileJob& Job)
{
	Job.ForEachSingleShaderJob(
		[](FShaderCompileJob& SingleJob)
		{
			if (SingleJob.Input.DumpDebugInfoPath.IsEmpty())
			{
				SingleJob.Input.DumpDebugInfoPath = GShaderCompileJobManager->CreateShaderDebugInfoPath(SingleJob.Input);
				// Any reissued jobs due to this condition will dump debug information, so increment the dump count here
				GShaderCompileJobManager->IncrementNumDumpedShaderSources();
			}
		}
	);
}

void FShaderCompileInternalUtilities::DumpDebugInfo(FShaderCommonCompileJob& Job)
{
	FShaderCompileInternalUtilities::EnableDumpDebugInfoForRetry(Job);
	FShaderDebugDataContext Ctx;
	Job.OnComplete(Ctx);
}
