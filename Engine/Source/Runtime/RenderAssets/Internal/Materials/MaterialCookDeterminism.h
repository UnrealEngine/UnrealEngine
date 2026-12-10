// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringView.h"
#include "CoreGlobals.h"
#include "Logging/StructuredLog.h"
#include "Math/Color.h"
#include "Misc/Guid.h"
#include "RenderAssetsLogs.h"

// Helper functions to handle determinism during cooking
namespace CookDeterminism
{
	// Used to ensure that same object can get different values for different fields
	enum class ESeed : uint32
	{
		Expression = 0,
		Parameter,
		InterfaceInit,
		InterfaceDuplicate,
		InterfacePostLoad,
		Compile,
		FunctionInput,
		FunctionOutput,
		RerouteVariable,
		RerouteColor,
		Loop,
	};

	inline FLinearColor MakeRandomColor(FStringView Str, ESeed Seed)
	{
		if (IsRunningCookCommandlet())
		{
			uint32 Hue = 157 * (GetTypeHash(Str) + static_cast<uint32>(Seed));
			return FLinearColor::MakeFromHSV8((uint8)Hue, 255, 255);
		}

		return FLinearColor::MakeRandomColor();
	}

	inline FGuid NewGuid(FStringView Str, ESeed Seed)
	{
		if (IsRunningCookCommandlet())
		{
			return FGuid::NewDeterministicGuid(Str, static_cast<uint64>(Seed));
		}

		return FGuid::NewGuid();
	}

	inline void LogWarningIfCooking(FStringView Message)
	{
		if (IsRunningCookCommandlet())
		{
			UE_LOGFMT(LogMaterial, Warning, "Non-determinism in material cooking: {Str}", Message);
		}
	}
}
