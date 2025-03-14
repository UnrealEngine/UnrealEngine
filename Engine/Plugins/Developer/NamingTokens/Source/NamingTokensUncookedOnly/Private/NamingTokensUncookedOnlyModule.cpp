// Copyright Epic Games, Inc. All Rights Reserved.

#include "NamingTokensUncookedOnlyModule.h"

#include "Customization/NamingTokensCustomization.h"
#include "NamingTokenData.h"

#include "PropertyEditorModule.h"

void FNamingTokensUncookedOnlyModule::StartupModule()
{
	FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyModule.RegisterCustomPropertyTypeLayout(FNamingTokenData::StaticStruct()->GetFName(),
		FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FNamingTokensCustomization::MakeInstance));
}

void FNamingTokensUncookedOnlyModule::ShutdownModule()
{
	if (UObjectInitialized() && !IsEngineExitRequested())
	{
		if (FPropertyEditorModule* PropertyEditorModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
		{
			PropertyEditorModule->UnregisterCustomPropertyTypeLayout(FNamingTokenData::StaticStruct()->GetFName());
		}
	}
}

IMPLEMENT_MODULE(FNamingTokensUncookedOnlyModule, NamingTokensUncookedOnly)