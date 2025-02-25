// Copyright Epic Games, Inc. All Rights Reserved.

#include "NaniteHelper.h"
#include "Engine/EngineTypes.h"
#include "HAL/IConsoleManager.h"

namespace Nanite
{

void CorrectFallbackSettings(FMeshNaniteSettings& NaniteSettings, int32 NumTris, bool bIsAssembly, float DefaultRelativeError)
{
	static const auto CVarFallbackThreshold = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.Nanite.Builder.FallbackTriangleThreshold"));

	switch (NaniteSettings.FallbackTarget)
	{
		case ENaniteFallbackTarget::Auto:
			NaniteSettings.FallbackPercentTriangles = 1.0f;
			NaniteSettings.FallbackRelativeError = (!bIsAssembly && NumTris <= CVarFallbackThreshold->GetValueOnAnyThread()) ? 0.0f : DefaultRelativeError;
			break;
		case ENaniteFallbackTarget::PercentTriangles:
			NaniteSettings.FallbackRelativeError = 0.0f;
			break;
		case ENaniteFallbackTarget::RelativeError:
			NaniteSettings.FallbackPercentTriangles = 1.0f;
			break;
	}
}

}
