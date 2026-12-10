// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GlobalShaderCompileJobManager.h"

#include "GlobalShader.h"
#include "GlobalShaderMapCompiling.h"

#if WITH_EDITOR

FGlobalShaderCompileJobManager::~FGlobalShaderCompileJobManager()
{
	StopThreads();
}

void FGlobalShaderCompileJobManager::ProcessCompiledShaderMaps(TMap<int32, FShaderMapFinalizeResults>& CompiledShaderMaps, float)
{
	if (FShaderMapFinalizeResults* Results = CompiledShaderMaps.Find(GlobalShaderMapId))
	{
		ProcessCompiledGlobalShaders(Results->FinishedJobs);
		FScopeLock Lock(&CompileQueueSection);
		for (FShaderCommonCompileJobPtr& Job : Results->FinishedJobs)
		{
			ReleaseJob(Job);
		}
	}
	CompiledShaderMaps.Empty();
}

#endif // WITH_EDITOR
