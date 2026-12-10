// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	ShaderCompilerUtil.cpp: Implements FShaderCompileJobUtilities.
=============================================================================*/

#include "ShaderCompileJobsPrivate.h"

#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Interfaces/IShaderFormat.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Serialization/MemoryWriter.h"
#include "ShaderDiagnostics.h"
#include "ShaderFormatRegistry.h"

void FShaderCompileJobUtilities::ExecuteShaderCompileJob(FShaderCommonCompileJob& Job)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FShaderCompileJobUtilities::ExecuteShaderCompileJob);

	check(Job.GetStatus() != EShaderCompileJobStatus::Completed);

	auto* SingleJob = Job.GetSingleShaderJob();
	const TArray<const IShaderFormat*>& ShaderFormats = UE::ShaderFormats::GetAll();
	if (SingleJob)
	{
		const FName Format = (SingleJob->Input.ShaderFormat != NAME_None) ? SingleJob->Input.ShaderFormat : LegacyShaderPlatformToShaderFormat(EShaderPlatform(SingleJob->Input.Target.Platform));
		CompileShader(ShaderFormats, *SingleJob);
	}
	else
	{
		FShaderPipelineCompileJob* PipelineJob = Job.GetShaderPipelineJob();
		check(PipelineJob);

		EShaderPlatform Platform = (EShaderPlatform)PipelineJob->StageJobs[0]->Input.Target.Platform;
		const FName Format = LegacyShaderPlatformToShaderFormat(Platform);

		// Verify same platform on all stages
		for (int32 Index = 1; Index < PipelineJob->StageJobs.Num(); ++Index)
		{
			auto SingleStage = PipelineJob->StageJobs[Index];
			if (!SingleStage)
			{
				UE_LOGF(LogShaderCompilers, Fatal, "Can't nest Shader Pipelines inside Shader Pipeline '%ls'!", PipelineJob->Key.ShaderPipeline->GetName());
			}
			else if (Platform != SingleStage->Input.Target.Platform)
			{
				UE_LOGF(LogShaderCompilers, Fatal, "Mismatched Target Platform %ls while compiling Shader Pipeline '%ls'.", *Format.GetPlainNameString(), PipelineJob->Key.ShaderPipeline->GetName());
			}
		}

		CompileShaderPipeline(ShaderFormats, PipelineJob);
	}

	Job.UpdateStatus(EShaderCompileJobStatus::Completed, EShaderCompileJobCompletionMethod::LocalExecution);
}
