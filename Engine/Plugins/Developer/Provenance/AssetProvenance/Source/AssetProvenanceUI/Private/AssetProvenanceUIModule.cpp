// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetProvenanceUIModule.h"

#include "IAssetProvenanceModule.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Provenance/Settings/SensitiveDataSettings.h"
#include "ProvenanceLineage/Commands/ProvenanceViewerCommands.h"
#include "Settings/SensitiveDataSettingsCustomization.h"

namespace UE::AssetProvenanceUI::ModuleDetail
{
constexpr const TCHAR* PropertyEditorModuleName = TEXT("PropertyEditor");
}

namespace UE::AssetProvenanceUI
{
void FAssetProvenanceUIModule::StartupModule()
{
	FProvenanceViewerCommands::Register();

	App = MakeUnique<FUnrealAssetProvenanceApp>(AssetProvenance::IAssetProvenanceModule::Get().GetProvenanceAccess());
	ProvenanceViewerMenu = MakeUnique<FProvenanceViewerMenuManager>();
	ProvenanceTestContextMenu = MakeUnique<FProvenanceTestContextMenuManager>();
	GenerativeAIBadge = MakeUnique<FGenerativeAIBadge>();

	FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(ModuleDetail::PropertyEditorModuleName);
	PropertyEditor.RegisterCustomPropertyTypeLayout(
		FAssetProvenance_SensitiveDataSettings::StaticStruct()->GetFName(),
		FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FSensitiveDataSettingsCustomization::MakeInstance)
		);
}

void FAssetProvenanceUIModule::ShutdownModule()
{
	FPropertyEditorModule* const PropertyEditor = FModuleManager::GetModulePtr<FPropertyEditorModule>(ModuleDetail::PropertyEditorModuleName);
	if (UObjectInitialized() && !IsEngineExitRequested() && PropertyEditor)
	{
		PropertyEditor->UnregisterCustomPropertyTypeLayout(FAssetProvenance_SensitiveDataSettings::StaticStruct()->GetFName());
	}

	GenerativeAIBadge.Reset();
	ProvenanceTestContextMenu.Reset();
	ProvenanceViewerMenu.Reset();
	App.Reset();

	FProvenanceViewerCommands::Unregister();
}

IMPLEMENT_MODULE(FAssetProvenanceUIModule, AssetProvenanceUI)
}
