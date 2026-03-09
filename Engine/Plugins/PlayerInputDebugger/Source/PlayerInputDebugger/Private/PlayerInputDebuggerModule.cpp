// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayerInputDebuggerModule.h"

#include "SPlayerInputDebugger.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Modules/ModuleManager.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "FPlayerInputDebuggerModule"

static const FName PlayerInputDebuggerTabName("PlayerInputDebugger");

void FPlayerInputDebuggerModule::StartupModule()
{
	MenusStartupHandle = UToolMenus::RegisterStartupCallback(
		FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FPlayerInputDebuggerModule::RegisterMenus));
}

void FPlayerInputDebuggerModule::ShutdownModule()
{
	UToolMenus::UnRegisterStartupCallback(MenusStartupHandle);
	UToolMenus::UnRegisterStartupCallback(this);

	if (UToolMenus* ToolMenus = UToolMenus::TryGet())
	{
		ToolMenus->UnregisterOwnerByName("PlayerInputDebugger");
	}

	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(PlayerInputDebuggerTabName);
}

void FPlayerInputDebuggerModule::RegisterMenus()
{
	FToolMenuOwnerScoped OwnerScoped("PlayerInputDebugger");

	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		PlayerInputDebuggerTabName,
		FOnSpawnTab::CreateRaw(this, &FPlayerInputDebuggerModule::SpawnTab))
		.SetDisplayName(LOCTEXT("TabTitle", "Player Input Debugger"))
		.SetMenuType(ETabSpawnerMenuType::Hidden);

	if (UToolMenu* ToolsMenu = UToolMenus::Get()->ExtendMenu("MainFrame.MainMenu.Tools"))
	{
		FToolMenuSection& Section = ToolsMenu->FindOrAddSection("Debugging", LOCTEXT("DebuggingSection", "Debugging"));
		Section.AddMenuEntry(
			"PlayerInputDebugger",
			LOCTEXT("MenuEntryLabel", "Player Input Debugger"),
			LOCTEXT("MenuEntryTooltip", "Open the Player Input Debugger window to inspect input events, connected devices, and Enhanced Input state."),
			FSlateIcon(),
			FExecuteAction::CreateLambda([]()
			{
				FGlobalTabmanager::Get()->TryInvokeTab(FName("PlayerInputDebugger"));
			}));
	}
}

TSharedRef<SDockTab> FPlayerInputDebuggerModule::SpawnTab(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		[
			SNew(SPlayerInputDebugger)
		];
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FPlayerInputDebuggerModule, PlayerInputDebugger)
