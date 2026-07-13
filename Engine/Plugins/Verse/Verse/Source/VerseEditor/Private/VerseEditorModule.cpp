// Copyright Epic Games, Inc. All Rights Reserved.

#include "ClassifiableSubsetCustomization.h"

#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"
#include "Modules/ModuleInterface.h"
#include "ClassifiableSubset.h"
#include "VerseMessageCustomizations.h"
#include "Localization/VerseMessage.h"

class FVerseEditorModule : public IModuleInterface
{
private:
	
public:
	virtual void StartupModule() override
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.RegisterCustomPropertyTypeLayout(verse::message::StaticClass()->GetFName(), FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FVerseMessageCustomization::MakeInstance));
	}
	
	virtual void ShutdownModule() override
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.UnregisterCustomPropertyTypeLayout(verse::message::StaticClass()->GetFName());
	}
};

IMPLEMENT_MODULE(FVerseEditorModule, VerseEditor)