// Copyright Epic Games, Inc. All Rights Reserved.

#include "ISemanticSearchEditorIntegrationsModule.h"

#include "ContentBrowserModule.h"
#include "ContentBrowser/SemanticSearchCB.h"
#include "Modules/ModuleManager.h"

namespace UE::SemanticSearch
{
	class FSemanticSearchEditorIntegrationsModule : public ISemanticSearchEditorIntegrationsModule
	{
	public:
		virtual void StartupModule() override;
		virtual void ShutdownModule() override;
	};

	void FSemanticSearchEditorIntegrationsModule::StartupModule()
	{
		ContentBrowser::RegisterContentBrowserExtension();
	}

	void FSemanticSearchEditorIntegrationsModule::ShutdownModule()
	{
		ContentBrowser::UnregisterContentBrowserExtension();
	}
}

IMPLEMENT_MODULE(UE::SemanticSearch::FSemanticSearchEditorIntegrationsModule, SemanticSearchEditorIntegrations)
