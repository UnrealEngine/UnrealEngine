// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LiveCodingSettings.h"
#include "Misc/App.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LiveCodingSettings)

ULiveCodingSettings::ULiveCodingSettings(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	FProperty* EngineModulesProperty = StaticClass()->FindPropertyByName("bPreloadEngineModules");
	check(EngineModulesProperty != nullptr);

	FProperty* EnginePluginModulesProperty = StaticClass()->FindPropertyByName("bPreloadEnginePluginModules");
	check(EnginePluginModulesProperty != nullptr);

	if (FApp::IsEngineInstalled())
	{
		EngineModulesProperty->ClearPropertyFlags(CPF_Edit);
		EnginePluginModulesProperty->ClearPropertyFlags(CPF_Edit);
	}

#if LC_VERSION == 2
	// Live Coding 2 does not use the module preload settings, so hide them. Their config values are kept for Live Coding 1.
	for (const TCHAR* PropertyName : { TEXT("bPreloadProjectModules"), TEXT("bPreloadProjectPluginModules"), TEXT("PreloadNamedModules") })
	{
		FProperty* Property = StaticClass()->FindPropertyByName(PropertyName);
		check(Property != nullptr);
		Property->ClearPropertyFlags(CPF_Edit);
	}
	EngineModulesProperty->ClearPropertyFlags(CPF_Edit);
	EnginePluginModulesProperty->ClearPropertyFlags(CPF_Edit);
#endif
}

