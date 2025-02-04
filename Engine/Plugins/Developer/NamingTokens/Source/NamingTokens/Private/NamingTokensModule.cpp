// Copyright Epic Games, Inc. All Rights Reserved.

#include "NamingTokensModule.h"

#include "Customization/NamingTokensCustomization.h"
#include "GlobalNamingTokens.h"
#include "NamingTokenData.h"
#include "NamingTokensEditorSubsystem.h"

#include "Editor.h"
#include "PropertyEditorModule.h"

#define LOCTEXT_NAMESPACE "FNamingTokensModule"

void FNamingTokensModule::StartupModule()
{
	FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyModule.RegisterCustomPropertyTypeLayout(FNamingTokenData::StaticStruct()->GetFName(),
		FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FNamingTokensCustomization::MakeInstance));

	FCoreDelegates::OnPostEngineInit.AddRaw(this, &FNamingTokensModule::OnPostEngineInit);
}

void FNamingTokensModule::ShutdownModule()
{
	if (UObjectInitialized() && !IsEngineExitRequested())
	{
		if (FPropertyEditorModule* PropertyEditorModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
		{
			PropertyEditorModule->UnregisterCustomPropertyTypeLayout(FNamingTokenData::StaticStruct()->GetFName());
		}
	}
	
	if (GEditor)
	{
		if (UNamingTokensEditorSubsystem* NamingTokensSubsystem = GEditor->GetEditorSubsystem<UNamingTokensEditorSubsystem>())
		{
			NamingTokensSubsystem->UnregisterGlobalNamespace(UGlobalNamingTokens::GetGlobalNamespace());
		}
	}
	
	FCoreDelegates::OnPostEngineInit.RemoveAll(this);
}

void FNamingTokensModule::OnPostEngineInit()
{
	if (GEditor)
	{
		if (UNamingTokensEditorSubsystem* NamingTokensSubsystem = GEditor->GetEditorSubsystem<UNamingTokensEditorSubsystem>())
		{
			if (!NamingTokensSubsystem->IsGlobalNamespaceRegistered(UGlobalNamingTokens::GetGlobalNamespace()))
			{
				NamingTokensSubsystem->RegisterGlobalNamespace(UGlobalNamingTokens::GetGlobalNamespace());
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FNamingTokensModule, NamingTokens)