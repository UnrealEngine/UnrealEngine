// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorModule.h"
#include "MetaHumanCharacter.h"
#include "ThumbnailRendering/MetaHumanCharacterThumbnailRenderer.h"
#include "MetaHumanCharacterEditorCommands.h"
#include "MetaHumanCharacterEditorLog.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "MetaHumanCharacterAssetObserver.h"
#include "Tools/MetaHumanCharacterEditorWardrobeTools.h"
#include "Tools/MetaHumanCharacterEditorCostumeTools.h"
#include "Tools/MetaHumanCharacterEditorSkinTool.h"
#include "Tools/MetaHumanCharacterEditorMakeupTool.h"
#include "Tools/MetaHumanCharacterEditorBodyEditingTools.h"
#include "Tools/MetaHumanCharacterEditorConformTool.h"
#include "Tools/MetaHumanCharacterEditorSubTools.h"
#include "Tools/MetaHumanCharacterEditorPipelineTools.h"
#include "Tools/Customizations/MetaHumanCharacterEditorWardrobeToolCustomization.h"
#include "Tools/Customizations/MetaHumanCharacterEditorCostumeToolCustomization.h"
#include "Tools/Customizations/MetaHumanCharacterEditorBodyToolCustomizations.h"
#include "Tools/Customizations/MetaHumanCharacterEditorLegacyBodyToolCustomizations.h"
#include "Tools/Customizations/MetaHumanCharacterImportTemplatePropertiesCustomization.h"
#include "Tools/Customizations/MetaHumanCharacterEditorPipelineToolPropertiesCustomization.h"
#include "UI/Viewport/SMetaHumanCharacterEditorViewportToolBar.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "ThumbnailRendering/ThumbnailManager.h"

DEFINE_LOG_CATEGORY(LogMetaHumanCharacterEditor)

FMetaHumanCharacterEditorModule& FMetaHumanCharacterEditorModule::GetChecked()
{
	return FModuleManager::GetModuleChecked<FMetaHumanCharacterEditorModule>(UE_MODULE_NAME);
}

void FMetaHumanCharacterEditorModule::StartupModule()
{
	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));

	PropertyModule.RegisterCustomClassLayout(UMetaHumanCharacterEditorBodyFitToolProperties::StaticClass()->GetFName(),
											 FOnGetDetailCustomizationInstance::CreateStatic(&FMetaHumanCharacterEditorBodyToolDetailCustomization::MakeInstance));

	PropertyModule.RegisterCustomClassLayout(UMetaHumanCharacterEditorLegacyBodyToolProperties::StaticClass()->GetFName(),
											 FOnGetDetailCustomizationInstance::CreateStatic(&FMetaHumanCharacterEditorLegacyBodyToolDetailCustomization::MakeInstance));

	PropertyModule.RegisterCustomClassLayout(UMetaHumanCharacterEditorWardrobeToolProperties::StaticClass()->GetFName(),
											FOnGetDetailCustomizationInstance::CreateStatic(&FMetaHumanCharacterEditorWardrobeToolDetailCustomization::MakeInstance));

	PropertyModule.RegisterCustomClassLayout(UMetaHumanCharacterEditorCostumeToolProperties::StaticClass()->GetFName(),
											FOnGetDetailCustomizationInstance::CreateStatic(&FMetaHumanCharacterEditorCostumeToolDetailCustomization::MakeInstance));

	PropertyModule.RegisterCustomClassLayout(UMetaHumanEnvironmentProperties::StaticClass()->GetFName(),
											FOnGetDetailCustomizationInstance::CreateStatic(&FMetaHumanCharacterEnvironmentDetailsCustomization::MakeInstance));

	PropertyModule.RegisterCustomClassLayout(UMetaHumanCharacterImportTemplateProperties::StaticClass()->GetFName(),
											FOnGetDetailCustomizationInstance::CreateStatic(&FMetaHumanCharacterImportTemplatePropertiesCustomization::MakeInstance));

	PropertyModule.RegisterCustomClassLayout(UMetaHumanCharacterEditorPipelineToolProperties::StaticClass()->GetFName(),
											FOnGetDetailCustomizationInstance::CreateStatic(&FMetaHumanCharacterEditorPipelineToolPropertiesCustomization::MakeInstance));

	FMetaHumanCharacterEditorCommands::Register();
	FMetaHumanCharacterEditorDebugCommands::Register();
	FMetaHumanCharacterEditorToolCommands::Register();

	FMetaHumanCharacterEditorStyle::Register();

	// Register the thumbnail renderer
	UThumbnailManager::Get().RegisterCustomRenderer(UMetaHumanCharacter::StaticClass(), UMetaHumanCharacterThumbnailRenderer::StaticClass());
}

void FMetaHumanCharacterEditorModule::ShutdownModule()
{
	FMetaHumanCharacterEditorCommands::Unregister();
	FMetaHumanCharacterEditorDebugCommands::Unregister();
	FMetaHumanCharacterEditorToolCommands::Unregister();
	FMetaHumanCharacterEditorStyle::Unregister();

	if (FPropertyEditorModule* PropertyModulePtr = FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
	{
		PropertyModulePtr->UnregisterCustomClassLayout(UMetaHumanCharacterEditorSkinToolProperties::StaticClass()->GetFName());
		PropertyModulePtr->UnregisterCustomClassLayout(UMetaHumanCharacterEditorMakeupToolProperties::StaticClass()->GetFName());
		PropertyModulePtr->UnregisterCustomClassLayout(UMetaHumanCharacterEditorBodyFitToolProperties::StaticClass()->GetFName());
		PropertyModulePtr->UnregisterCustomClassLayout(UMetaHumanCharacterEditorLegacyBodyToolProperties::StaticClass()->GetFName());
		PropertyModulePtr->UnregisterCustomClassLayout(UMetaHumanCharacterEditorCostumeToolProperties::StaticClass()->GetFName());
		PropertyModulePtr->UnregisterCustomClassLayout(UMetaHumanEnvironmentProperties::StaticClass()->GetFName());
		PropertyModulePtr->UnregisterCustomClassLayout(UMetaHumanCharacterEditorSubToolsProperties::StaticClass()->GetFName());
		PropertyModulePtr->UnregisterCustomClassLayout(UMetaHumanCharacterImportTemplateProperties::StaticClass()->GetFName());
	}
}

IMPLEMENT_MODULE(FMetaHumanCharacterEditorModule, MetaHumanCharacterEditor);