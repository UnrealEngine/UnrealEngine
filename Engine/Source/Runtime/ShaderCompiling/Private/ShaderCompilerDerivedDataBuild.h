// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ShaderCompileJobManager.h"

#if WITH_EDITOR

#include "Templates/PimplPtr.h"

namespace UE
{

/**
 * Compiles each shader job with one Compile<Format>Shader or Compile<Format>ShaderPipeline derived data build,
 * executed remotely by a build worker. Jobs that cannot be built remotely are compiled in-process on this thread.
 * Builds of jobs from canceled shader maps are canceled.
 */
class FShaderCompileDerivedDataBuildThreadRunnable final : public FShaderCompileThreadRunnableBase
{
public:
	explicit FShaderCompileDerivedDataBuildThreadRunnable(FShaderCompileJobManager* InManager);
	~FShaderCompileDerivedDataBuildThreadRunnable() = default;

	static bool IsEnabled();

	EShaderCompilerWorkerType GetWorkerType() const final
	{
		return EShaderCompilerWorkerType::Distributed;
	}

	int32 CompilingLoop() final;

	void OnShaderMapsCanceled(TConstArrayView<int32> ShaderMapIds) final;

	void ForEachPendingJob(const FShaderCompileJobCallback& PendingJobCallback) const final;

private:
	const TCHAR* GetThreadName() const final;

	void CancelBuilds();

	struct FState;
	TPimplPtr<FState> State;
};

} // UE

#endif // WITH_EDITOR
