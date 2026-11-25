// Copyright Epic Games, Inc. All Rights Reserved.

#include "DistanceFieldSupport.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "HAL/IConsoleManager.h"
#include "RenderUtils.h"

bool DoesPlatformSupportDistanceFields(const FStaticShaderPlatform Platform)
{
	return FDataDrivenShaderPlatformInfo::GetSupportsDistanceFields(Platform);
}

bool DoesProjectSupportDistanceFields()
{
	static const auto CVarGenerateDF = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.GenerateMeshDistanceFields"));
	static const auto CVarDFIfNoHWRT = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.DistanceFields.SupportEvenIfHardwareRayTracingSupported"));

	return DoesPlatformSupportDistanceFields(GMaxRHIShaderPlatform)
		&& CVarGenerateDF && CVarGenerateDF->GetValueOnAnyThread() != 0
		&& ((CVarDFIfNoHWRT && CVarDFIfNoHWRT->GetValueOnAnyThread() != 0) || !IsRayTracingAllowed());
}
