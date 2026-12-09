// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorSysConfigAssistantModule.h"

#include "Features/EditorSysConfigFeatureGraphicsDriver.h"
#include "Features/EditorSysConfigFeatureMinimumSpecs.h"
#include "Features/IModularFeatures.h"
#include "Framework/Commands/UICommandList.h"
#include "Interfaces/IMainFrameModule.h"
#include "Modules/ModuleManager.h"
#include "Toolkits/GlobalEditorCommonCommands.h"

#if PLATFORM_WINDOWS
#include "Windows/EditorSysConfigFeatureLastAccessTime.h"
#include "Windows/EditorSysConfigFeatureSmartAppControl.h"
#include "Windows/EditorSysConfigFeatureUSNJournal.h"
#endif

class FEditorSysConfigAssistantModule : public IEditorSysConfigAssistantModule
{
public:
	FEditorSysConfigAssistantModule() = default;
	~FEditorSysConfigAssistantModule() = default;

	// ~Begin IModuleInterface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	// ~End IModuleInterface

	virtual bool CanShowSystemConfigAssistant() override;
	virtual void ShowSystemConfigAssistant() override;
private:
	FEditorSysConfigFeatureGraphicsDriver GraphicsDriverFeature;
	FEditorSysConfigFeatureMinimumSpecs MinimumSpecsFeature;
#if PLATFORM_WINDOWS
	FEditorSysConfigFeatureLastAccessTime LastAccessTimeFeature;
	FEditorSysConfigFeatureSmartAppControl SmartAppControlFeature;
	FEditorSysConfigFeatureUSNJournal USNJournalFeature;
#endif // PLATFORM_WINDOWS
};

void FEditorSysConfigAssistantModule::StartupModule()
{
	IModularFeatures::Get().RegisterModularFeature(GraphicsDriverFeature.GetModularFeatureName(), &GraphicsDriverFeature);
	IModularFeatures::Get().RegisterModularFeature(MinimumSpecsFeature.GetModularFeatureName(), &MinimumSpecsFeature);
#if PLATFORM_WINDOWS
	IModularFeatures::Get().RegisterModularFeature(LastAccessTimeFeature.GetModularFeatureName(), &LastAccessTimeFeature);
	IModularFeatures::Get().RegisterModularFeature(SmartAppControlFeature.GetModularFeatureName(), &SmartAppControlFeature);
	IModularFeatures::Get().RegisterModularFeature(USNJournalFeature.GetModularFeatureName(), &USNJournalFeature);
#endif // PLATFORM_WINDOWS
}

void FEditorSysConfigAssistantModule::ShutdownModule()
{
#if PLATFORM_WINDOWS
	IModularFeatures::Get().UnregisterModularFeature(USNJournalFeature.GetModularFeatureName(), &USNJournalFeature);
	IModularFeatures::Get().UnregisterModularFeature(SmartAppControlFeature.GetModularFeatureName(), &SmartAppControlFeature);
	IModularFeatures::Get().UnregisterModularFeature(LastAccessTimeFeature.GetModularFeatureName(), &LastAccessTimeFeature);
#endif // PLATFORM_WINDOWS
	IModularFeatures::Get().UnregisterModularFeature(MinimumSpecsFeature.GetModularFeatureName(), &MinimumSpecsFeature);
	IModularFeatures::Get().UnregisterModularFeature(GraphicsDriverFeature.GetModularFeatureName(), &GraphicsDriverFeature);
}

bool FEditorSysConfigAssistantModule::CanShowSystemConfigAssistant()
{
	// EditorPerformance binds the command when it wires up the panel, so a missing binding means there is no panel to show.
	IMainFrameModule* MainFrameModule = FModuleManager::GetModulePtr<IMainFrameModule>("MainFrame");
	if (!MainFrameModule)
	{
		return false;
	}

	FGlobalEditorCommonCommands::Register();
	return MainFrameModule->GetMainFrameCommandBindings()->IsActionMapped(FGlobalEditorCommonCommands::Get().OpenEditorDiagnosticsSystemConfig);
}

void FEditorSysConfigAssistantModule::ShowSystemConfigAssistant()
{
	// This plugin cannot open the panel directly, so it triggers the command EditorPerformance bound. An unbound
	// command means the panel is not wired up, so there is deliberately no fallback.
	if (IMainFrameModule* MainFrameModule = FModuleManager::GetModulePtr<IMainFrameModule>("MainFrame"))
	{
		FGlobalEditorCommonCommands::Register();
		MainFrameModule->GetMainFrameCommandBindings()->TryExecuteAction(
			FGlobalEditorCommonCommands::Get().OpenEditorDiagnosticsSystemConfig.ToSharedRef());
	}
}

IMPLEMENT_MODULE(FEditorSysConfigAssistantModule, EditorSysConfigAssistant)
