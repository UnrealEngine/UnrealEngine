// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationRewindSettings.h"

#include "Math/UnrealMathUtility.h"
#include "UObject/UnrealType.h"

UNavigationRewindSettings::UNavigationRewindSettings()
{
	CategoryName = "Plugins";
}

void UNavigationRewindSettings::PostInitProperties()
{
	Super::PostInitProperties();
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		ApplyRecordingLimits(NAME_None, ECVF_SetByProjectSetting);
	}
}

void UNavigationRewindSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	ApplyRecordingLimits(PropertyChangedEvent.GetPropertyName(), ECVF_SetByConsole);
	SaveConfig();
	Super::PostEditChangeProperty(PropertyChangedEvent);
}

void UNavigationRewindSettings::ApplyRecordingLimits(FName PropertyName, EConsoleVariableFlags Priority) const
{
	if (PropertyName.IsNone() || PropertyName == GET_MEMBER_NAME_CHECKED(UNavigationRewindSettings, PolygonWindowTiles))
	{
		if (IConsoleVariable* const Window = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Tiles.WindowTiles")))
		{
			Window->Set(PolygonWindowTiles, Priority);
		}
	}
	if (PropertyName.IsNone() || PropertyName == GET_MEMBER_NAME_CHECKED(UNavigationRewindSettings, PolygonBandwidthKB))
	{
		if (IConsoleVariable* const Bandwidth = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Tiles.BytesPerSecond")))
		{
			Bandwidth->Set(FMath::RoundToInt32(PolygonBandwidthKB * 1024.), Priority);
		}
	}
}
