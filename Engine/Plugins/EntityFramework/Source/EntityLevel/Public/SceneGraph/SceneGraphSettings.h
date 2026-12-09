// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "Engine/DeveloperSettings.h"
#include "Misc/ConfigCacheIni.h"
#include "UObject/ObjectMacros.h"

#include "SceneGraphSettings.generated.h"

// This class handles all the scene graph settings set on the base .ini file
UCLASS(Config=SceneGraphSettings ,defaultconfig)
class USceneGraphSettings : public UObject
{
	GENERATED_BODY()
public:

	// It will load the base .ini file and will initialize the properties below with the corresponding values
	USceneGraphSettings();

	// Checks if the given Scene Graph class is under an allowed domain
	bool IsSceneGraphClassDomainOnAllowedList(const UClass* SceneGraphClass) const;

	// Checks if given a Scene Graph entity class, should we skip this entity for analytics
	bool ShouldSkipSceneGraphEntity(const UClass* SceneGraphEntityClass) const;

	// Checks if given a Scene Graph component class, should we skip this component for analytics
	bool ShouldSkipSceneGraphComponent(const UClass* SceneGraphComponentClass) const;
private:

	// List of all the scene graph domains allowed
	UPROPERTY(GlobalConfig)
	TArray<FString> AllowedSceneGraphDomainsForAnalytics;

	// List of all scene graph entities we should skip
	UPROPERTY(GlobalConfig)
	TArray<FString> SkipSceneGraphEntitiesForAnalytics;

	// List of all scene graph components we should skip
	UPROPERTY(GlobalConfig)
	TArray<FString> SkipSceneGraphComponentsForAnalytics;

	TSet<FString> AllowedSceneGraphDomainsForAnalyticsSet;
	TSet<FString> SkipSceneGraphEntitiesForAnalyticsSet;
	TSet<FString> SkipSceneGraphComponentsForAnalyticsSet;
	
	FConfigFile ThemeConfig;
};