// Copyright Epic Games, Inc. All Rights Reserved.

#include "GDKTargetSettings.h"
#include "Settings/ProjectPackagingSettings.h"
#include "Interfaces/IPluginManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GDKTargetSettings)

UGDKTargetSettings::UGDKTargetSettings(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}


TArray<FString> UGDKTargetSettings::GetKnownDeviceTypes()
{
	return TArray<FString>();
}

TArray<FString> UGDKTargetSettings::GetKnownIntelligentDeliveryFeatures()
{
	TArray<FString> KnownFeatures;
	for ( const FGDKIntelligentDeliveryFeature& Feature : IntelligentDeliveryFeatures )
	{
		KnownFeatures.AddUnique(Feature.Id);
	}

	KnownFeatures.Sort();
	return KnownFeatures;	
}

TArray<FString> UGDKTargetSettings::GetKnownCultureStageIds()
{
	return GetDefault<UProjectPackagingSettings>()->CulturesToStage;	
}

TArray<FString> UGDKTargetSettings::GetKnownDLCNames()
{
	TArray<FString> KnownDLC;

	for (TSharedRef<IPlugin> Plugin : IPluginManager::Get().GetEnabledPluginsWithContent())
	{
		if (Plugin->GetType() == EPluginType::Project && Plugin->GetLoadedFrom() == EPluginLoadedFrom::Project && Plugin->GetDescriptor().SupportsTargetPlatform(GetPlatformName()) )
		{
			FString DLCName = Plugin->GetName();
			KnownDLC.Add(DLCName);
		}
	}

	return KnownDLC;
}

bool UGDKTargetSettings::CanEditProductId() const
{
	return StoreId.IsEmpty();
}
