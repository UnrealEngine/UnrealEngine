// Copyright Epic Games, Inc. All Rights Reserved.


#include "AIAssistant.h"

#include "Editor.h"
#include "Framework/Application/MenuStack.h"
#include "Framework/Application/SlateApplication.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"
#include "HAL/PlatformApplicationMisc.h"

#include "AIAssistantCommands.h"
#include "AIAssistantInputProcessor.h"
#include "AIAssistantLog.h"
#include "AIAssistantStyle.h"
#include "AIAssistantSubsystem.h"
#include "AIAssistantWebBrowser.h"

#define LOCTEXT_NAMESPACE "FAIAssistantModule"


//
// Statics.
//


static const FName AIAssistantTabName("AIAssistant");


static UAIAssistantSubsystem* GetAIAssistantSubsystem()
{
	return GEditor->GetEditorSubsystem<UAIAssistantSubsystem>();
}


//
// FAIAssistantModule
//


void FAIAssistantModule::StartupModule()
{
	FAIAssistantStyle::Initialize();
	FAIAssistantStyle::ReloadTextures();

	FAIAssistantCommands::Register();
	
	PluginCommands = MakeShareable(new FUICommandList);

	PluginCommands->MapAction(
		FAIAssistantCommands::Get().OpenPluginWindow,
		FExecuteAction::CreateRaw(this, &FAIAssistantModule::PluginButtonClicked),
		FCanExecuteAction());

	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FAIAssistantModule::RegisterMenus));
	
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(AIAssistantTabName, FOnSpawnTab::CreateRaw(this, &FAIAssistantModule::OnSpawnPluginTab))
		.SetDisplayName(LOCTEXT("FAIAssistantTabTitle", "AI Assistant"))
		.SetMenuType(ETabSpawnerMenuType::Hidden)
		.SetIcon(FSlateIcon("AIAssistantStyle","AIAssistant.OpenPluginWindow"));

	
	InputProcessor = MakeShared<FAIAssistantInputProcessor>();

	// Some scenarios, like commandlets, don't have slate initialized
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().RegisterInputPreProcessor(InputProcessor);
	}
}


void FAIAssistantModule::ShutdownModule()
{
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(InputProcessor);
	}
	InputProcessor.Reset();

	
	UToolMenus::UnRegisterStartupCallback(this);

	UToolMenus::UnregisterOwner(this);

	FAIAssistantStyle::Shutdown();

	FAIAssistantCommands::Unregister();

	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(AIAssistantTabName);
}


void FAIAssistantModule::PluginButtonClicked()
{
	FGlobalTabmanager::Get()->TryInvokeTab(AIAssistantTabName);
}


bool FAIAssistantModule::OpenWindow() const
{
	if (PluginCommands.IsValid())
	{
		if (PluginCommands->TryExecuteAction(FAIAssistantCommands::Get().OpenPluginWindow.ToSharedRef()))
		{
			return true;
		}
		else
		{
			UE_LOG(LogAIAssistant, Error, TEXT("Could not execute action to open chat window."));
			return false;
		}
	}
	else
	{
		UE_LOG(LogAIAssistant, Error, TEXT("Could not get plugin commands to open chat window."));
		return false;
	}
}


TSharedPtr<SAIAssistantWebBrowser> FAIAssistantModule::GetAIAssistantWebBrowserWidget() const
{
	return AIAssistantWebBrowserWidget;
}


void FAIAssistantModule::ShowContextMenu(const FString& SelectedString, const FVector2f& ClientLocation) const
{
	const bool bIsSelectedTextValid = (!SelectedString.IsEmpty());

	
	FMenuBuilder MenuBuilder(true, nullptr);

	MenuBuilder.AddMenuEntry(
		FText::FromString("Copy"),
		FText::FromString("Copy selected text to the clipboard."),
		FSlateIcon("AIAssistantStyle", "AIAssistant.Copy"),
		FUIAction(
			FExecuteAction::CreateLambda([SelectedString]() -> void
			{
				// When chosen.

				FPlatformApplicationMisc::ClipboardCopy(*SelectedString);
			}),
			FCanExecuteAction::CreateLambda([bIsSelectedTextValid]() -> bool
			{
				// Whether is enabled.

				return bIsSelectedTextValid;
			})
		)
	);

	
	const FGeometry Geometry = AIAssistantWebBrowserWidget->GetCachedGeometry();
	const FVector2f ScreenLocation = Geometry.LocalToAbsolute(ClientLocation);
	
	FSlateApplication::Get().PushMenu(
		AIAssistantWebBrowserWidget.ToSharedRef(),
		FWidgetPath(),
		MenuBuilder.MakeWidget(),
		ScreenLocation,
		FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu)
	);
}


void FAIAssistantModule::RegisterMenus()
{
	// Owner will be used for cleanup in call to UToolMenus::UnregisterOwner().
	FToolMenuOwnerScoped OwnerScoped(this);

	{
		UToolMenu* Menu = UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu.Window");

		FToolMenuSection& Section = Menu->FindOrAddSection("WindowLayout");

		Section.AddMenuEntryWithCommandList(FAIAssistantCommands::Get().OpenPluginWindow, PluginCommands);
	}

	{
		UToolMenu* ToolbarMenu = UToolMenus::Get()->ExtendMenu("LevelEditor.LevelEditorToolBar");

		FToolMenuSection& Section = ToolbarMenu->FindOrAddSection("Settings");

		FToolMenuEntry& Entry = Section.AddEntry(FToolMenuEntry::InitToolBarButton(FAIAssistantCommands::Get().OpenPluginWindow));

		Entry.SetCommandList(PluginCommands);
	}
}


TSharedRef<SDockTab> FAIAssistantModule::OnSpawnPluginTab(const FSpawnTabArgs& SpawnTabArgs)
{
	AIAssistantWebBrowserWidget = SNew(SAIAssistantWebBrowser);
	
	
	TSharedRef<SDockTab> DockTabWidget = SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		[
			AIAssistantWebBrowserWidget.ToSharedRef()
		];

	
	return DockTabWidget;
}


#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FAIAssistantModule, AIAssistant)
