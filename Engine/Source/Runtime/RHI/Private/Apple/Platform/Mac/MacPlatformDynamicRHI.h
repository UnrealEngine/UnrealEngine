// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "Misc/ConfigCacheIni.h"

//------------------------------------------------------------------------------
// MARK: - Mac Platform Dynamic RHI Routines
//

namespace UE
{
namespace FMacPlatformDynamicRHI
{

bool ShouldPreferFeatureLevelES31()
{
	// Same game user setting the Windows RHI reads.
	FString PreferredFeatureLevelName;
	return !GIsEditor
		&& GConfig->GetString(TEXT("D3DRHIPreference"), TEXT("PreferredFeatureLevel"), PreferredFeatureLevelName, GGameUserSettingsIni)
		&& PreferredFeatureLevelName == TEXT("es31");
}

void AddTargetedShaderFormats(TArray<FString>& TargetedShaderFormats)
{
	GConfig->GetArray(TEXT("/Script/MacTargetPlatform.MacTargetSettings"), TEXT("TargetedRHIs"), TargetedShaderFormats, GEngineIni);
}

} // namespace FMacPlatformDynamicRHI
} // namespace UE

namespace FPlatformDynamicRHI = UE::FMacPlatformDynamicRHI;
