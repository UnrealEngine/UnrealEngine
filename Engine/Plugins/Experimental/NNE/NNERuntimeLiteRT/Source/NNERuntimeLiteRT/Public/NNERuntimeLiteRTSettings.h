// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "NNERuntimeLiteRTSettings.generated.h"

/** NPU compilation policy for a model. */
UENUM()
enum class ENNERuntimeLiteRTNpuCompilationPolicy : uint8
{
	/** No AOT variant at cook; the model JIT-compiles on device at load. */
	JitOnly UMETA(DisplayName = "JIT Only"),

	/** Compile AOT variant(s) at cook time (one per configured SoC); the device JIT-compiles when no variant matches. */
	PreferAot UMETA(DisplayName = "Prefer AOT"),

	/**
	 * Compile AOT variant(s) at cook time (one per configured SoC) and omit the model's LiteRT data when any cannot be
	 * produced; the device never JIT-compiles this model.
	 */
	AotOnly UMETA(DisplayName = "AOT Only")
};

/** Per-model runtime settings for NNERuntimeLiteRT. */
UCLASS()
class NNERUNTIMELITERT_API UNNERuntimeLiteRTSettings : public UObject
{
	GENERATED_BODY()

public:
	/** NPU compilation policy for this model. */
	UPROPERTY(EditAnywhere, Category = "LiteRT Runtime", meta = (DisplayName = "NPU Compilation Policy"))
	ENNERuntimeLiteRTNpuCompilationPolicy NpuCompilationPolicy = ENNERuntimeLiteRTNpuCompilationPolicy::JitOnly;
};
