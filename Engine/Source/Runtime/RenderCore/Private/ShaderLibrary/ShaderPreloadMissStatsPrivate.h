// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Hash/ShaderHash.h"

namespace UE::ShaderLibrary::Private
{
	struct FShaderPreloadWaitRecord
	{
		float WaitMs = 0.0f;
		/** When the wait started and ended (FPlatformTime, microseconds). */
		uint64 StartUs = 0;
		uint64 EndUs = 0;
		bool bWaited = false;
		bool bCold = false;
		bool bCritical = false;
	};

	/**
	 * The archives fill this on a blocking wait inside CreateShader, when r.ShaderCodeLibrary.PreloadMissStats is on.
	 * FShaderMapResource_SharedCode::CreateRHIShaderOrCrash clears it before GetOrCreateShader and reads it right after, on the same thread.
	 */
	extern thread_local FShaderPreloadWaitRecord GLastShaderPreloadWait;

	void RecordShaderPreloadWait(float WaitMs, bool bCold);
	/** False inside FAllowPreloadWaitScope, on the async loading thread and in parallel loading tasks. */
	bool IsShaderPreloadWaitCritical();
	/** Names the current thread and the task it runs, for the blocking wait warning. */
	FString GetShaderPreloadWaitContext();
	void RecordShaderPreloadMiss(const FShaderHash& ShaderMapHash, const FShaderHash& ShaderHash, const FShaderPreloadWaitRecord& Wait);
}
