// Copyright Epic Games, Inc. All Rights Reserved.

#include "TerminalModule.h"

#include "ITerminalSession.h"
#include "STerminal.h"
#include "TerminalSubsystem.h"
#include "Editor.h"

#include "Framework/Application/SlateApplication.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBar.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

DEFINE_LOG_CATEGORY(LogTerminal);

IMPLEMENT_MODULE(FTerminalModule, Terminal)

#define LOCTEXT_NAMESPACE "FTerminalModule"

static const FName TerminalTabName("Terminal");

void FTerminalModule::StartupModule()
{
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TerminalTabName, FOnSpawnTab::CreateRaw(this, &FTerminalModule::SpawnTerminalTab))
		.SetDisplayName(LOCTEXT("Terminal", "Terminal"))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetToolsCategory())
		.SetReuseTabMethod(FOnFindTabToReuse::CreateLambda([](const FTabId&)
		{
			return TSharedPtr<SDockTab>();
		}));
}

void FTerminalModule::ShutdownModule()
{
	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TerminalTabName);
}

TSharedRef<SDockTab> FTerminalModule::SpawnTerminalTab(const FSpawnTabArgs& SpawnTabArgs)
{
	TSharedRef<SScrollBar> Scrollbar = SNew(SScrollBar)
		.Orientation(Orient_Vertical)
		.AlwaysShowScrollbar(true)
		.Thickness(FVector2D(6.0f, 6.0f));

	TSharedRef<STerminal> TerminalWidget = SNew(STerminal)
		.ExternalScrollbar(Scrollbar);

	TSharedRef<SDockTab> DockTab = SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				TerminalWidget
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				Scrollbar
			]
		];

	// Auto-focus the terminal widget when the user clicks on the tab header so it
	// is immediately ready for keyboard input.  Only respond to UserClickedOnTab  -
	// other causes (programmatic activation, layout restoration on startup) must be
	// ignored because SetKeyboardFocus itself triggers tab activation, which might
	// create a feedback loop.
	TWeakPtr<STerminal> WeakTerminal = TerminalWidget;
	DockTab->SetOnTabActivated(SDockTab::FOnTabActivatedCallback::CreateLambda(
		[WeakTerminal](TSharedRef<SDockTab>, ETabActivationCause ActivationCause)
		{
			if (ActivationCause != ETabActivationCause::UserClickedOnTab)
			{
				return;
			}

			if (TSharedPtr<STerminal> Terminal = WeakTerminal.Pin())
			{
				FSlateApplication::Get().SetKeyboardFocus(Terminal);
			}
		}));

	return DockTab;
}

#undef LOCTEXT_NAMESPACE
