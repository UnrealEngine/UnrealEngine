// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseClassTypeRegistryGameFeatureObserver.h"
#include "VerseClassTypeRegistry.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseClassTypeRegistryGameFeatureObserver)

void UVerseClassTypeRegistryGameFeatureObserver::OnGameFeatureUnregistering(const UGameFeatureData* GameFeatureData, const FString& PluginName, const FString& PluginURL)
{
	if (Registry)
	{
		TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(*PluginName);
		if (Plugin.IsValid() && Plugin->CanContainVerse())
		{
			Registry->OnVersePluginDismounted(*Plugin);
		}
	}
}
