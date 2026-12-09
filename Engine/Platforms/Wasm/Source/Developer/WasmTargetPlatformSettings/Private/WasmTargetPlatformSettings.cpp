// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	WasmTargetPlatform.cpp: Implements the FWasmTargetPlatform class.
=============================================================================*/

#include "WasmTargetPlatformSettings.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/FileManager.h"
#include "Misc/ScopeLock.h"
#if WITH_ENGINE
#include "AudioCompressionSettings.h"
#include "Sound/SoundWave.h"
#endif

#if PLATFORM_WINDOWS
#include "Windows/WindowsPlatformMisc.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogWasmTargetPlatform, Log, All);


 /* FWasmTargetPlatform structors
 *****************************************************************************/

FWasmTargetPlatformSettings::FWasmTargetPlatformSettings( )
	: TTargetPlatformSettingsBase()
{
#if WITH_ENGINE
	TextureLODSettings = nullptr; // These are registered by the device profile system.
	StaticMeshLODSettings.Initialize(this);
	//GetConfigSystem()->GetBool(TEXT("/Script/Engine.RendererSettings"), TEXT("r.DistanceFields"), bDistanceField, GEngineIni);
	//GetConfigSystem()->GetInt(TEXT("/Script/Engine.RendererSettings"), TEXT("r.Mobile.ShadingPath"), MobileShadingPath, GEngineIni);
	//GetConfigSystem()->GetBool(TEXT("/Script/Engine.RendererSettings"), TEXT("r.Mobile.Forward.EnableClusteredReflections"), bMobileForwardEnableClusteredReflections, GEngineIni);
#endif
}


 
static FName NAME_WEBGPU_MOBILE(TEXT("SF_WEBGPU_MOBILE"));

void FWasmTargetPlatformSettings::GetAllPossibleShaderFormats( TArray<FName>& OutFormats ) const
{
	OutFormats.AddUnique(NAME_WEBGPU_MOBILE);
}


void FWasmTargetPlatformSettings::GetAllTargetedShaderFormats( TArray<FName>& OutFormats ) const
{
	GetAllPossibleShaderFormats(OutFormats);
}


#if WITH_ENGINE

const class FStaticMeshLODSettings& FWasmTargetPlatformSettings::GetStaticMeshLODSettings( ) const
{
	return StaticMeshLODSettings;
}


const UTextureLODSettings& FWasmTargetPlatformSettings::GetTextureLODSettings() const
{
	return *TextureLODSettings;
}

#endif
