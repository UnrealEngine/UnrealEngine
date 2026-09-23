// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/CustomizableObjectGameFeatureObserver.h"

#include "MuCO/ICustomizableObjectEditorModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CustomizableObjectGameFeatureObserver)

void UCustomizableObjectGameFeatureObserver::OnGameFeatureUnregistering(const UGameFeatureData* GameFeatureData, const FString& PluginName, const FString& PluginURL)
{
	if (ICustomizableObjectEditorModule* Module = ICustomizableObjectEditorModule::Get())
	{
		Module->ReleasePendingLoadsForPlugin(PluginName);
	}
}
