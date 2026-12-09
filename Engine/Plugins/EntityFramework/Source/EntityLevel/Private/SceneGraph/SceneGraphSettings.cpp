// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "SceneGraph/SceneGraphSettings.h"

#include "Containers/VersePath.h"
#include "Misc/ConfigCacheIni.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SceneGraphSettings)

USceneGraphSettings::USceneGraphSettings()
{
	const FString SceneGraphSettingsSectionName = TEXT("SceneGraphSettings");
	const FString AllowedSceneGraphDomainsAttribName = TEXT("AllowedSceneGraphDomainsForAnalytics");
	const FString SkipSceneGraphEntitiesAttribName = TEXT("SkipSceneGraphEntitiesForAnalytics");
	const FString SkipSceneGraphComponentsAttribName = TEXT("SkipSceneGraphComponentsForAnalytics");
	
	const bool bLoadedIni = FConfigCacheIni::LoadLocalIniFile(ThemeConfig, *SceneGraphSettingsSectionName, true);
	check(bLoadedIni);

	if (const FConfigSection* SceneGraphSettingsConfigSection = ThemeConfig.FindSection(SceneGraphSettingsSectionName))
	{
		TArray<FConfigValue> AllowedSceneGraphDomainsConfigValues;
		SceneGraphSettingsConfigSection->MultiFind(*AllowedSceneGraphDomainsAttribName, AllowedSceneGraphDomainsConfigValues);
		for (FConfigValue AllowedSceneGraphDomainsConfigValue : AllowedSceneGraphDomainsConfigValues)
		{
			AllowedSceneGraphDomainsForAnalytics.Add(AllowedSceneGraphDomainsConfigValue.GetValue());
		}
		AllowedSceneGraphDomainsForAnalyticsSet.Reserve(AllowedSceneGraphDomainsForAnalytics.Num());
		for(const FString& Path : AllowedSceneGraphDomainsForAnalytics)
		{
			AllowedSceneGraphDomainsForAnalyticsSet.Add(Path);
		}
		AllowedSceneGraphDomainsForAnalytics.Empty();

		TArray<FConfigValue> SkipSceneGraphEntitiesConfigValues;
		SceneGraphSettingsConfigSection->MultiFind(*SkipSceneGraphEntitiesAttribName, SkipSceneGraphEntitiesConfigValues);
		for (FConfigValue SkipSceneGraphEntitiesConfigValue : SkipSceneGraphEntitiesConfigValues)
		{
			SkipSceneGraphEntitiesForAnalytics.Add(SkipSceneGraphEntitiesConfigValue.GetValue());
		}
		SkipSceneGraphEntitiesForAnalyticsSet.Reserve(SkipSceneGraphEntitiesForAnalytics.Num());
		for(const FString& Path : SkipSceneGraphEntitiesForAnalytics)
		{
			SkipSceneGraphEntitiesForAnalyticsSet.Add(Path);
		}
		SkipSceneGraphEntitiesForAnalytics.Empty();

		TArray<FConfigValue> SkipSceneGraphComponentsConfigValues;
		SceneGraphSettingsConfigSection->MultiFind(*SkipSceneGraphComponentsAttribName, SkipSceneGraphComponentsConfigValues);
		for (FConfigValue SkipSceneGraphComponentsConfigValue : SkipSceneGraphComponentsConfigValues)
		{
			SkipSceneGraphComponentsForAnalytics.Add(SkipSceneGraphComponentsConfigValue.GetValue());
		}
		SkipSceneGraphComponentsForAnalyticsSet.Reserve(SkipSceneGraphComponentsForAnalytics.Num());
		for(const FString& Path : SkipSceneGraphComponentsForAnalytics)
		{
			SkipSceneGraphComponentsForAnalyticsSet.Add(Path);
		}
		SkipSceneGraphComponentsForAnalytics.Empty();
	}
}

bool USceneGraphSettings::IsSceneGraphClassDomainOnAllowedList(const UClass* SceneGraphClass) const
{
	if (SceneGraphClass)
	{
		UE::Core::FVersePath VersePath = SceneGraphClass->GetVersePath();
		FString VerseDomain = VersePath.GetVerseDomain();

		return AllowedSceneGraphDomainsForAnalyticsSet.Contains(VerseDomain);
	}

	return false;
}

bool USceneGraphSettings::ShouldSkipSceneGraphEntity(const UClass* SceneGraphEntityClass) const
{
	if (SceneGraphEntityClass)
	{
		UE::Core::FVersePath VersePath = SceneGraphEntityClass->GetVersePath();
		FString VersePathString = VersePath.ToString();

		return SkipSceneGraphEntitiesForAnalyticsSet.Contains(VersePathString);
	}
	
	return false;
}

bool USceneGraphSettings::ShouldSkipSceneGraphComponent(const UClass* SceneGraphComponentClass) const
{
	if (SceneGraphComponentClass)
	{
		UE::Core::FVersePath VersePath = SceneGraphComponentClass->GetVersePath();
		FString VersePathString = VersePath.ToString();
		
		return SkipSceneGraphComponentsForAnalyticsSet.Contains(VersePathString);
	}

	return false;
}
