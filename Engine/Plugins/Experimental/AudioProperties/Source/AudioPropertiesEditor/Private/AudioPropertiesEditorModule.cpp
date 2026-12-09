// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioPropertiesEditorModule.h"

#include "AssetToolsModule.h"
#include "AssetRegistry/AssetData.h"
#include "AudioPropertiesEditorLogCategory.h"
#include "AudioPropertiesSheetBuilderInstantiator.h"
#include "AudioPropertiesSheetInheritanceTreeInstantiator.h"
#include "AudioPropertiesEditorMenus.h"
#include "ToolMenus.h"
#include "AudioPropertiesDetailsInjector.h"
#include "AudioPropertiesSheetAssetDetails.h"
#include "AudioPropertiesSheetDetails.h"
#include "Features/IModularFeatures.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"

namespace AudioPropertiesEditorModule
{
	static const FName AssetToolsModuleName = TEXT("AssetTools");
}

void FAudioPropertiesEditorModule::StartupModule()
{
	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(AudioPropertiesEditorModule::AssetToolsModuleName).Get();
	
	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyModule.RegisterCustomPropertyTypeLayout("AudioPropertiesSheet", FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FAudioPropertiesSheetDetails::MakeInstance));
	PropertyModule.NotifyCustomizationModuleChanged();

	PropertyModule.RegisterCustomClassLayout("AudioPropertiesSheetAsset", FOnGetDetailCustomizationInstance::CreateStatic(&FAudioPropertiesSheetAssetDetails::MakeInstance));

	DetailsInjectorBuilder = MakeShared<FAudioPropertiesDetailsInjectorBuilder>();

	IModularFeatures::Get().RegisterModularFeature(AudioPropertiesDetailsInjector::BuilderModularFeatureName, DetailsInjectorBuilder.Get());

	PropertiesSheetBuilder = MakeShared<FAudioPropertiesSheetBuilderInstantiator>();
	PropertiesSheetBuilder->ExtendContentBrowserSelectionMenu();

	InheritanceTreeInstantiator = MakeShared<FAudioPropertiesSheetInheritanceTreeInstantiator>();
	InheritanceTreeInstantiator->RegisterTabSpawner();
	InheritanceTreeInstantiator->ExtendContentBrowserSelectionMenu();
}

void FAudioPropertiesEditorModule::ShutdownModule()
{
	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyModule.UnregisterCustomPropertyTypeLayout("AudioPropertiesSheet");
	PropertyModule.NotifyCustomizationModuleChanged();
	
	IModularFeatures::Get().UnregisterModularFeature(AudioPropertiesDetailsInjector::BuilderModularFeatureName, DetailsInjectorBuilder.Get());
	DetailsInjectorBuilder.Reset();

	//The menu entries capture the instantiators, so remove them before the instantiators are destroyed
	if (UToolMenus* ToolMenus = UToolMenus::TryGet())
	{
		ToolMenus->UnregisterOwnerByName(AudioPropertiesEditorMenus::MenuOwnerName);
	}

	if (InheritanceTreeInstantiator)
	{
		InheritanceTreeInstantiator->UnregisterTabSpawner();
		InheritanceTreeInstantiator.Reset();
	}
}

void FAudioPropertiesEditorModule::OpenPropertySheetTreeView(const FAssetData& InSheet)
{
	if (!InheritanceTreeInstantiator)
	{
		UE_LOGF(LogAudioPropertiesEditor, Warning, "Failed to open the property sheet tree view for %ls: the inheritance tree instantiator does not exist", *InSheet.GetObjectPathString());
		return;
	}

	FAudioPropertiesSheetInheritanceTreeInstantiator::OpenSheetEditors(MakeArrayView(&InSheet, 1));
}

void FAudioPropertiesEditorModule::OpenPropertySheetBuilder(const FAssetData& InSource)
{
	if (!PropertiesSheetBuilder)
	{
		UE_LOGF(LogAudioPropertiesEditor, Warning, "Failed to open the property sheet builder for %ls: the builder instantiator does not exist", *InSource.GetObjectPathString());
		return;
	}

	if (InSource.IsValid())
	{
		TArray<TSoftObjectPtr<UObject>> SourceObjects = { TSoftObjectPtr<UObject>(InSource.ToSoftObjectPath()) };
		PropertiesSheetBuilder->CreateBuilderWidget(SourceObjects);
	}
}

IMPLEMENT_MODULE(FAudioPropertiesEditorModule, AudioPropertiesEditor);