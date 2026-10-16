// Copyright Epic Games, Inc. All Rights Reserved.

#include "ISemanticSearchEditorIntegrationsModule.h"

#include "ContentBrowserModule.h"
#include "ContentBrowser/SearchResultScoreStore.h"
#include "ContentBrowser/SemanticSearchCB.h"
#include "CoreGlobals.h"
#include "ISemanticSearchModule.h"
#include "Details/SemanticSearchSettingsDetails.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Settings/SemanticSearchSettings.h"
#include "ToolMenus.h"
#include "Widgets/SSemanticSearchIndexDialog.h"

#define LOCTEXT_NAMESPACE "SemanticSearchEditorIntegrations"

namespace UE::SemanticSearch
{
	class FSemanticSearchEditorIntegrationsModule : public ISemanticSearchEditorIntegrationsModule
	{
	public:
		virtual void StartupModule() override;
		virtual void ShutdownModule() override;

	private:
		void RegisterToolsMenuEntry();
		void UpdateEnabledState();
		FDelegateHandle EnabledChangedHandle;
	};

	void FSemanticSearchEditorIntegrationsModule::StartupModule()
	{
		// Existing Content Browsers retain an inert, hidden override while disabled so live enabling works.
		ContentBrowser::RegisterContentBrowserExtension();
		EnabledChangedHandle = ISemanticSearchModule::OnEnabledChanged().AddRaw(
			this, &FSemanticSearchEditorIntegrationsModule::UpdateEnabledState);
		UpdateEnabledState();
		ContentBrowser::RegisterScoreBadgeGenerator();

		UToolMenus::RegisterStartupCallback(
			FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FSemanticSearchEditorIntegrationsModule::RegisterToolsMenuEntry));

		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.RegisterCustomClassLayout(
			USemanticSearchSettings::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(&FSemanticSearchSettingsDetails::MakeInstance));
	}

	void FSemanticSearchEditorIntegrationsModule::ShutdownModule()
	{
		ISemanticSearchModule::OnEnabledChanged().Remove(EnabledChangedHandle);
		UToolMenus::UnRegisterStartupCallback(this);
		UToolMenus::UnregisterOwner(this);
		if (UObjectInitialized() && !IsEngineExitRequested() && FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
		{
			FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
			PropertyModule.UnregisterCustomClassLayout(USemanticSearchSettings::StaticClass()->GetFName());
		}

		ContentBrowser::UnregisterScoreBadgeGenerator();
		ContentBrowser::UnregisterContentBrowserExtension();
	}

	void FSemanticSearchEditorIntegrationsModule::UpdateEnabledState()
	{
		if (!ISemanticSearchModule::IsEnabled())
		{
			ContentBrowser::FSearchResultScoreStore::Get().Clear();
		}
	}

	void FSemanticSearchEditorIntegrationsModule::RegisterToolsMenuEntry()
	{
		FToolMenuOwnerScoped Owner(this);
		UToolMenu* ToolsMenu = UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu.Tools");
		if (!ToolsMenu)
		{
			return;
		}

		FToolMenuSection& Section = ToolsMenu->FindOrAddSection("SemanticSearch");
		Section.AddMenuEntry(
			"SemanticSearchIndex",
			LOCTEXT("MenuLabel", "Semantic Search"),
			LOCTEXT("MenuTooltip", "View and manage the semantic search index"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([]()
			{
				SSemanticSearchIndexDialog::Open();
			}),
			FCanExecuteAction::CreateStatic(&ISemanticSearchModule::IsEnabled),
			FIsActionChecked(),
			FIsActionButtonVisible::CreateStatic(&ISemanticSearchModule::IsEnabled))
		);
	}
}

IMPLEMENT_MODULE(UE::SemanticSearch::FSemanticSearchEditorIntegrationsModule, SemanticSearchEditorIntegrations)

#undef LOCTEXT_NAMESPACE
