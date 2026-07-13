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
	
	FName VerseMessageTypeName;
	
public:
	virtual void StartupModule() override
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		VerseMessageTypeName = verse::message::StaticClass()->GetFName();
		PropertyModule.RegisterCustomPropertyTypeLayout(VerseMessageTypeName, FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FVerseMessageCustomization::MakeInstance));
	}
	
	virtual void ShutdownModule() override
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.UnregisterCustomPropertyTypeLayout(VerseMessageTypeName);
	}
};

IMPLEMENT_MODULE(FVerseEditorModule, VerseEditor)