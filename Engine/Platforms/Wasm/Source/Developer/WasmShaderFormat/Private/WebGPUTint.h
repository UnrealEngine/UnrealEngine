// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::WebGPUShaderFormat
{
	enum class ETintResult : uint8
	{
		Translated,
		// Tint rejected the module or hit an internal compiler error on it
		ShaderFailed,
		// Tint could not run: no library on this host, no call thread, or an internal library failure
		Unavailable,
	};

	uint32 GetTintVersionHash();

	ETintResult TranslateSpirvToWgsl(TConstArrayView<uint32> Spirv, FString& OutWgsl, FString& OutError);

	ETintResult ValidateWgsl(const FString& Wgsl, FString& OutError);
}
