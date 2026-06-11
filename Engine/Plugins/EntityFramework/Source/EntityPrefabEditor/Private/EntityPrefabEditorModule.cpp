// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityPrefabEditorModule.h"

#include "ThumbnailRendering/ThumbnailManager.h"

#include "EntityPrefabThumbnailRenderer.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "ISettingsModule.h"
#include "EntityPrefabEditorSettings.h"

#include "Misc/App.h"
#include "Misc/CoreDelegates.h"

#define LOCTEXT_NAMESPACE "EntityPrefab"

class FEntityPrefabEditorModule : public IEntityPrefabEditorModule
{
public:
	FEntityPrefabEditorModule(): bThumbnailRendererRegistered(false)  {}

	void RegisterThumbnailRenderer();
	void UnregisterThumbnailRenderer();

protected:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	void OnPostEngineInit();
	void OnEnginePreExit();

	bool bThumbnailRendererRegistered;
};

namespace UE::EntityPrefabEditorModule::Local
{
	static bool bEnablePrefabThumbnails = true;

	// CVar to enable prefab thumbnail rendering
	static FAutoConsoleVariableRef CvarEnablePrefabThumbnails(
	TEXT("EntityPrefabEditor.EnablePrefabThumbnails"),
	bEnablePrefabThumbnails,
	TEXT("If true, enables thumbnail rendering for prefabs."),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* /*CVar*/)
	{
		if(FEntityPrefabEditorModule* PrefabEditorModule = FModuleManager::Get().GetModulePtr<FEntityPrefabEditorModule>(TEXT("EntityPrefabEditor")))
		{
			if (bEnablePrefabThumbnails)
			{
				PrefabEditorModule->RegisterThumbnailRenderer();
			}
			else
			{
				PrefabEditorModule->UnregisterThumbnailRenderer();
			}
		}
	}));

}

void FEntityPrefabEditorModule::StartupModule()
{
	FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FEntityPrefabEditorModule::OnPostEngineInit);
	FCoreDelegates::OnEnginePreExit.AddRaw(this, &FEntityPrefabEditorModule::OnEnginePreExit);

	if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
	{
		SettingsModule->RegisterSettings("Editor", "Plugins", "Entity Prefab Editor",
			LOCTEXT("EntityPrefabEditorSettingsName", "Entity Prefab Editor"),
			LOCTEXT("EntityPrefabEditorSettingsDescription", "Configure Entity Prefab Editor."),
			GetMutableDefault<UEntityPrefabEditorSettings>()
		);
	}
}

void FEntityPrefabEditorModule::ShutdownModule()
{
	if (ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings"))
	{
		SettingsModule->UnregisterSettings("Editor", "Plugins", "Entity Prefab Editor");
	}

	UnregisterThumbnailRenderer();
	FCoreDelegates::GetOnPostEngineInit().RemoveAll(this);
}

void FEntityPrefabEditorModule::OnPostEngineInit()
{
	if(UE::EntityPrefabEditorModule::Local::bEnablePrefabThumbnails)
	{
		RegisterThumbnailRenderer();
	}
}

void FEntityPrefabEditorModule::OnEnginePreExit()
{
	// Unregister/destroy existing thumbnail renderer while it's still safe to do before all subsystems are valid 
	UnregisterThumbnailRenderer();
}

void FEntityPrefabEditorModule::RegisterThumbnailRenderer()
{
	if (FApp::CanEverRender() && !bThumbnailRendererRegistered)
	{
		UThumbnailManager::Get().RegisterCustomRenderer(UEntityPrefab::StaticClass(), UEntityPrefabThumbnailRenderer::StaticClass());
		bThumbnailRendererRegistered = true;
	}
}

void FEntityPrefabEditorModule::UnregisterThumbnailRenderer()
{
	if (bThumbnailRendererRegistered)
	{
		UThumbnailManager::Get().UnregisterCustomRenderer(UEntityPrefab::StaticClass());
		bThumbnailRendererRegistered = false;
		// Trigger GC to make sure thumbnail renderer is destroyed here enough(before it's collected somewhere too late where World/Level it's referencing are already gone)
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}
}

IMPLEMENT_MODULE(FEntityPrefabEditorModule, EntityPrefabEditor)

#undef LOCTEXT_NAMESPACE
