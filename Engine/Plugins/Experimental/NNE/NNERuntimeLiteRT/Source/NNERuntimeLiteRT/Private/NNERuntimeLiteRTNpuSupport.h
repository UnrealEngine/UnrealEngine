// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_NNE_RUNTIME_LITERT

#include "Containers/UnrealString.h"
#include "Misc/Optional.h"

namespace UE::NNERuntimeLiteRT::Private
{
	/** Result of NPU dispatch preparation. */
	struct FNpuDispatchSetup
	{
		FString Directory;                // Handed to LiteRT as its dispatch-library dir.
		bool bJitCompilerPresent = false; // The vendor's JIT compiler set (compiler plugin + prepare library) is staged; false = AOT-only deployment.
	};

	/** Prepares and returns the directory to hand LiteRT as its NPU dispatch/compiler-plugin dir. */
	TOptional<FNpuDispatchSetup> PrepareNpuDispatchDirectory();

	/** Probes the device's SoC-model system properties and returns the canonical SoC tag. */
	FString GetDeviceSocModel();
}

#endif // WITH_NNE_RUNTIME_LITERT
