// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_NNE_RUNTIME_LITERT

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Optional.h"
#include "NNERuntimeLiteRTNpuSupport.h"
#include "Templates/SharedPointer.h"

THIRD_PARTY_INCLUDES_START
// MSVC C4722 suppression for litert::LogBeforeAbort destructor (v2.1.5 inlined
// in litert_macros.h; body never returns but upstream doesn't mark [[noreturn]]).
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4722)
#endif
#include "litert/cc/litert_environment.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
THIRD_PARTY_INCLUDES_END

namespace UE::NNERuntimeLiteRT::Private
{
	// RAII for raw DLL handles — TArray<void*> doesn't free them, this wrapper does.
	struct FOwnedDllHandles
	{
		TArray<void*> Handles;

		FOwnedDllHandles() = default;
		FOwnedDllHandles(const FOwnedDllHandles&) = delete;
		FOwnedDllHandles& operator=(const FOwnedDllHandles&) = delete;

		~FOwnedDllHandles()
		{
			for (void* Handle : Handles)
			{
				FPlatformProcess::FreeDllHandle(Handle);
			}
		}
	};

	// litert::Environment teardown calls into the LiteRT runtime (lives in the DLLs), so Environment
	// must be destroyed before these handles are freed. Enforced below via declaration order — keep
	// FLiteRTEnvironment::LiteRTEnvironment last.
	struct FLiteRTRuntime
	{
		FOwnedDllHandles DllHandles;
		::LiteRtRuntimeCApiStruct CApiTable {};
	};

	// TSharedPtr so this survives GC-deferred destruction past module shutdown.
	struct FLiteRTEnvironment
	{
		// Loads SharedLibPath, resolves the LiteRT C-API table, and creates the litert::Environment.
		// Optionally wires the NPU vendor library directory and JIT compiler presence into the environment
		static TSharedPtr<FLiteRTEnvironment> Make(const FString& SharedLibPath, const TOptional<FNpuDispatchSetup>& NpuSetup);

		FLiteRTRuntime Runtime;

		TOptional<FNpuDispatchSetup> NpuDispatchSetup; // dispatch leaf in codeCacheDir + JIT compiler presence; unset when NPU is unavailable
		TOptional<litert::Environment> LiteRTEnvironment; // Must be last: destroyed first, before Runtime's DLLs unload.
	};
}

#endif // WITH_NNE_RUNTIME_LITERT
