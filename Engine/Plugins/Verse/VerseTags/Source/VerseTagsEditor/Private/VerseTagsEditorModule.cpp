// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTagsEditorModule.h"

#include "ClassifiableSubset.h"
#include "ClassifiableSubsetCustomization.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "SolEditorSettings.h"
#include "Tag.h"
#include "UObject/Field.h"
#include "UObject/UnrealType.h"
#include "VerseTagInstanceContainer.h"
#include "VerseTagInstanceContainerCustomization.h"
#include "VerseTagTypeInfo.h"
#include "VerseTagTypeInfoContainer.h"
#include "VerseTagTypeInfoContainerCustomization.h"
#include "VerseTagTypeInfoCustomization.h"

class FVerseTagsEditorModule : public IVerseTagsEditorModule
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	void OnPostEngineInit();
};

// Helper class to deal with the fact that an @editable classifiable_subset only accepts tags as the parametric argument for now. 
// This class allows almost all implementation of the classifiable_subset customization to exist in the verse plugin except for this
// setup class that declares what type should be used as base type. And when the day comes that we have better verse type info 
// during runtime we can simply remove this helper class.
class FClassifiableSubsetTagCustomization : public FClassifiableSubsetCustomization
{
public:
	FClassifiableSubsetTagCustomization()
	: FClassifiableSubsetCustomization(*verse::tag::StaticClass())
	{
	}

	static TSharedRef<IPropertyTypeCustomization> MakeInstance()
	{
		return MakeShareable(new FClassifiableSubsetTagCustomization());
	}
};

void FVerseTagsEditorModule::OnPostEngineInit()
{
	// @note VerseTags plugin is in a different location in cooked vs uncooked builds
	USolEditorUserSettings::AddNativeScriptTemplateDirectory(FPaths::Combine(FPaths::EngineDir(), TEXT("Plugins/Verse/VerseTags/Source/VerseTagsEditor/ScriptTemplates")));
	USolEditorUserSettings::AddNativeScriptTemplateDirectory(FPaths::Combine(FPaths::EngineDir(), TEXT("Restricted/NotForLicensees/Plugins/Verse/VerseTags/Source/VerseTagsEditor/ScriptTemplates")));
}

void FVerseTagsEditorModule::StartupModule()
{
	if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");

		PropertyModule.RegisterCustomPropertyTypeLayout(FVerseTagTypeInfo::StaticStruct()->GetFName(), FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FVerseTagTypeInfoCustomization::MakeInstance));
		PropertyModule.RegisterCustomPropertyTypeLayout(FVerseTagTypeInfoContainer::StaticStruct()->GetFName(), FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FVerseTagTypeInfoContainerCustomization::MakeInstance));
		PropertyModule.RegisterCustomPropertyTypeLayout(FVerseTagInstanceContainer::StaticStruct()->GetFName(), FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FVerseTagInstanceContainerCustomization::MakeInstance));
		PropertyModule.RegisterCustomPropertyTypeLayout(verse::classifiable_subset::StaticClass()->GetFName(), FOnGetPropertyTypeCustomizationInstance::CreateStatic(FClassifiableSubsetTagCustomization::MakeInstance));

		PropertyModule.NotifyCustomizationModuleChanged();
	}

	FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FVerseTagsEditorModule::OnPostEngineInit);
}

void FVerseTagsEditorModule::ShutdownModule()
{
	FCoreDelegates::GetOnPostEngineInit().RemoveAll(this);

	if (UObjectInitialized() && !IsEngineExitRequested() && FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");

		PropertyModule.UnregisterCustomPropertyTypeLayout(FVerseTagTypeInfo::StaticStruct()->GetFName());
		PropertyModule.UnregisterCustomPropertyTypeLayout(FVerseTagTypeInfoContainer::StaticStruct()->GetFName());
		PropertyModule.UnregisterCustomPropertyTypeLayout(FVerseTagInstanceContainer::StaticStruct()->GetFName());
		PropertyModule.UnregisterCustomPropertyTypeLayout(verse::classifiable_subset::StaticClass()->GetFName());

		PropertyModule.NotifyCustomizationModuleChanged();
	}
}

IMPLEMENT_MODULE(FVerseTagsEditorModule, VerseTagsEditor)

