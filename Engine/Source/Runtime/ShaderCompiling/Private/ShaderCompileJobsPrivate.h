// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Shared by the cpp files of the shader compile job system.

#pragma once

#include "ShaderCompileJobManager.h"
#include "ShaderCompiler/ShaderCompilerInternal.h"
#include "DerivedDataCache.h"
#include "ProfilingDebugging/CookStats.h"

#include <atomic>

// Configuration to retry shader compile through workers after a worker has been abandoned
static constexpr int32 GSingleThreadedRunsIdle = -1;

namespace ShaderCompilerCookStats
{
	extern std::atomic<double> AsyncCompileTimeSec;
}

namespace ShaderCompiler
{
	bool IsJobCacheDebugValidateEnabled();
	bool IsRemoteCompilingAllowed();
	bool IsDumpShaderDebugInfoAlwaysEnabled();
}

class FShaderCompileJobUtilities
{
public:
	static void ExecuteShaderCompileJob(FShaderCommonCompileJob& Job);
};
