// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	LinuxTargetPlatformClasses.cpp: Implements the module's UClasses.
=============================================================================*/

#include "CoreMinimal.h"
#include "LinuxTargetSettings.h"
#include "LinuxTargetPlatformSettings.h"
#include "Misc/ConfigCacheIni.h"


/* ULinuxTargetSettings structors
 *****************************************************************************/

ULinuxTargetSettings::ULinuxTargetSettings( const FObjectInitializer& ObjectInitializer )
	: Super(ObjectInitializer)
{ }

void ULinuxTargetSettings::PostInitProperties()
{
	Super::PostInitProperties();

	FProperty* RayTracingModeProperty = GetClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(ULinuxTargetSettings, RayTracingMode));
	if (RayTracingModeProperty)
	{
		FConfigFile LocalEngineIni;
		FConfigFile* EngineIni = FConfigCacheIni::FindOrLoadPlatformConfig(LocalEngineIni, TEXT("Engine"), TEXT("Linux"));

		// Convert and delete deprecated properties
		// Deprecated properties are automatically deleted from .inis when updated via UpdateSinglePropertyInConfigFile()
		bool bOldEnableRayTracing = false;
		if (EngineIni->GetBool(LINUX_SECTION_TEXT, TEXT("bEnableRayTracing"), bOldEnableRayTracing))
		{
			RayTracingMode = bOldEnableRayTracing ? ETargetSettingsRayTracingRuntimeMode::Full : ETargetSettingsRayTracingRuntimeMode::Disabled;
			UpdateSinglePropertyInConfigFile(RayTracingModeProperty, GetDefaultConfigFilename());
			UpdateSinglePropertyInConfigFile(GetClass()->FindPropertyByName(FName(TEXT("bEnableRayTracing"))), GetDefaultConfigFilename());
		}
	}
}
