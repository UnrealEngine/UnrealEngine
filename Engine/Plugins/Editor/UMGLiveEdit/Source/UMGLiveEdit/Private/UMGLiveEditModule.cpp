// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Editor.h"
#include "Framework/Commands/UICommandList.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"
#include "UMGEditorModule.h"
#include "UMGLiveEditCommands.h"
#include "UMGLiveEditDesignerExtension.h"
#include "UMGLiveEditSettings.h"

#define LOCTEXT_NAMESPACE "UMGLiveEditModule"

/** Registers the live edit switch, its designer toolbar toggle and the LIVE indicator. */
class FUMGLiveEditModule : public IModuleInterface
{
public:
	//~ Begin IModuleInterface Interface
	virtual void StartupModule() override
	{
		UE::UMGLiveEdit::ApplySavedLiveEditInPIE();

		FUMGLiveEditCommands::Register();
		CommandList = MakeShared<FUICommandList>();
		CommandList->MapAction(
			FUMGLiveEditCommands::Get().ToggleLiveEditInPIE,
			FExecuteAction::CreateStatic([]() { UE::UMGLiveEdit::SetLiveEditInPIE(!UE::UMGLiveEdit::bLiveEditInPIE); }),
			FCanExecuteAction(),
			FIsActionChecked::CreateStatic([]() { return UE::UMGLiveEdit::bLiveEditInPIE; }));

		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FUMGLiveEditModule::RegisterMenus));

		DesignerExtensionFactory = MakeShared<FUMGLiveEditDesignerExtensionFactory>();
		IUMGEditorModule& UMGEditorModule = FModuleManager::LoadModuleChecked<IUMGEditorModule>(TEXT("UMGEditor"));
		UMGEditorModule.GetDesignerExtensibilityManager()->AddDesignerExtensionFactory(DesignerExtensionFactory.ToSharedRef());
	}

	virtual void ShutdownModule() override
	{
		if (IUMGEditorModule* UMGEditorModule = FModuleManager::GetModulePtr<IUMGEditorModule>(TEXT("UMGEditor")))
		{
			UMGEditorModule->GetDesignerExtensibilityManager()->RemoveDesignerExtensionFactory(DesignerExtensionFactory.ToSharedRef());
		}
		DesignerExtensionFactory.Reset();

		UToolMenus::UnRegisterStartupCallback(this);
		UToolMenus::UnregisterOwner(this);

		CommandList.Reset();
		FUMGLiveEditCommands::Unregister();
	}
	//~ End IModuleInterface Interface

private:
	void RegisterMenus()
	{
		FToolMenuOwnerScoped OwnerScoped(this);

		UToolMenu* Toolbar = UToolMenus::Get()->ExtendMenu(TEXT("AssetEditor.WidgetBlueprintEditor.ToolBar.DesignerName"));
		FToolMenuSection& Section = Toolbar->FindOrAddSection(TEXT("UMGLiveEdit"));
		FToolMenuEntry& Entry = Section.AddEntry(FToolMenuEntry::InitToolBarButton(
			FUMGLiveEditCommands::Get().ToggleLiveEditInPIE,
			TAttribute<FText>(),
			TAttribute<FText>::CreateStatic(&FUMGLiveEditModule::GetToggleToolTip),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.Refresh")),
			NAME_None,
			FName(TEXT("ToggleLiveEditInPIE"))));
		Entry.SetCommandList(CommandList);
	}

	static FText GetToggleToolTip()
	{
		if (!UE::UMGLiveEdit::bLiveEditInPIE)
		{
			return LOCTEXT("ToggleOffToolTip", "Live Edit in PIE is off. Turn it on to apply designer edits to the running PIE widgets. Tree edits apply on commit; property, animation, graph and binding changes apply after Compile.");
		}
		return GEditor && GEditor->IsPlayingSessionInEditor()
			? LOCTEXT("ToggleActiveToolTip", "Live Edit in PIE is active. Tree edits apply on commit; property, animation, graph and binding changes apply after Compile.")
			: LOCTEXT("ToggleWaitingToolTip", "Live Edit in PIE is on and waiting for PIE. Tree edits apply on commit; property, animation, graph and binding changes apply after Compile.");
	}

	TSharedPtr<FUICommandList> CommandList;
	TSharedPtr<FUMGLiveEditDesignerExtensionFactory> DesignerExtensionFactory;
};

IMPLEMENT_MODULE(FUMGLiveEditModule, UMGLiveEdit)

#undef LOCTEXT_NAMESPACE
