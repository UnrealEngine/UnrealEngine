// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "VerseColorStructCustomization.h"
#include "VerseLogging.h"

class FVerseColorsEditorModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

void FVerseColorsEditorModule::StartupModule()
{
	VERSE_LOG(Verbose, TEXT("VerseColorsEditor: StartupModule"));

	FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyModule.RegisterCustomPropertyTypeLayout(FName("Colors_color"), FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FVerseColorStructCustomization::MakeColorInstance));
	PropertyModule.RegisterCustomPropertyTypeLayout(FName("Colors_color_alpha"), FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FVerseColorStructCustomization::MakeColorAlphaInstance));
}

void FVerseColorsEditorModule::ShutdownModule()
{
	VERSE_LOG(Verbose, TEXT("VerseColorsEditor: ShutdownModule"));

	if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.UnregisterCustomPropertyTypeLayout(FName("Colors_color"));
		PropertyModule.UnregisterCustomPropertyTypeLayout(FName("Colors_color_alpha"));
	}
}

IMPLEMENT_MODULE(FVerseColorsEditorModule, VerseColorsEditor)
