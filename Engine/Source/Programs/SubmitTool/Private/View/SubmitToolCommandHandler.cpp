// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubmitToolCommandHandler.h"
#include "SubmitToolCommandList.h"
#include "SubmitToolMenu.h"
#include "Models/ModelInterface.h"
#include "Widgets/SubmitToolHelpWidget.h"
#include "Widgets/UserPrefsWidget.h"
#include "Logging/SubmitToolLog.h"
#include "Logging/LogMacros.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UICommandList.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Utils/SubmitToolUtils.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "FSubmitToolCommandHandler"

#if !UE_BUILD_SHIPPING
#include "ISlateReflectorModule.h"
#endif

TWeakPtr<SWindow> FSubmitToolCommandHandler::SettingsWindow;

void FSubmitToolCommandHandler::AddToCommandList(FModelInterface * InModelInterface, TSharedRef<FUICommandList> CommandList)
{
	FSubmitToolCommandList::Register();

	// Actions bind statically so they do not depend on this handler outliving the command list.
#if !UE_BUILD_SHIPPING
	CommandList->MapAction(
		FSubmitToolCommandList::Get().ForceCrashCommandInfo,
		FExecuteAction::CreateStatic(&FSubmitToolCommandHandler::OnForceCrashCommandPressed),
		FCanExecuteAction::CreateLambda([]() {return true; }),
		FIsActionChecked::CreateLambda([]() {return false; })
	);
	CommandList->MapAction(
		FSubmitToolCommandList::Get().WidgetReflectCommandInfo,
		FExecuteAction::CreateStatic(&FSubmitToolCommandHandler::OnWidgetReflectCommandPressed),
		FCanExecuteAction::CreateLambda([]() {return true; }),
		FIsActionChecked::CreateLambda([]() {return false; })
	);
#endif
	CommandList->MapAction(
		FSubmitToolCommandList::Get().SettingsCommandInfo,
		FExecuteAction::CreateStatic(&FSubmitToolCommandHandler::OpenSettingsWindow),
		FCanExecuteAction::CreateLambda([]() {return true; }),
		FIsActionChecked::CreateLambda([]() {return false; })
	);

	CommandList->MapAction(
		FSubmitToolCommandList::Get().HelpCommandInfo,
		FExecuteAction::CreateStatic(&FSubmitToolCommandHandler::OnHelpCommandPressed, InModelInterface),
		FCanExecuteAction::CreateLambda([]() {return true; }),
		FIsActionChecked::CreateLambda([]() {return false;})
	);

	CommandList->MapAction(
		FSubmitToolCommandList::Get().ExitCommandInfo,
		FExecuteAction::CreateStatic(&FSubmitToolCommandHandler::OnExitCommandPressed),
		FCanExecuteAction::CreateLambda([]() {return true; }),
		FIsActionChecked::CreateLambda([]() {return false; })
	);
}

#if !UE_BUILD_SHIPPING
void FSubmitToolCommandHandler::OnForceCrashCommandPressed()
{
	UE_FORCE_CRASH();
}

void FSubmitToolCommandHandler::OnWidgetReflectCommandPressed()
{
	FModuleManager::LoadModuleChecked<ISlateReflectorModule>("SlateReflector").DisplayWidgetReflector();
}
#endif

void FSubmitToolCommandHandler::OpenSettingsWindow()
{
	UE_LOGF(LogSubmitToolDebug, Log, "OpenSettingsWindow");

	if (const TSharedPtr<SWindow> ExistingWindow = SettingsWindow.Pin())
	{
		ExistingWindow->BringToFront();
		return;
	}

	// OpenWindow would refuse, and the discarded widget saves prefs when destroyed.
	if (FSlateApplication::Get().GetActiveModalWindow() != nullptr)
	{
		return;
	}

	SettingsWindow = OpenWindow(LOCTEXT("SettingsWindowHeader", "Settings"), SNew(SUserPrefsWidget), false);
}

void FSubmitToolCommandHandler::OnHelpCommandPressed(FModelInterface* InModelInterface)
{
	UE_LOGF(LogSubmitToolDebug, Log, "OnHelpCommandPressed");

	OpenWindow(LOCTEXT("WindowHeader", "Help"), SNew(SSubmitToolHelpWidget).ModelInterface(InModelInterface), true);
}

TSharedPtr<SWindow> FSubmitToolCommandHandler::OpenWindow(const FText& InTitle, const TSharedRef<SWidget>& InContent, bool bInModal)
{
	FSlateApplication& SlateApplicaton = FSlateApplication::Get();

	if (SlateApplicaton.GetActiveModalWindow() != nullptr)
	{
		return nullptr;
	}

	TSharedPtr<SWidget> ParentWidget = SlateApplicaton.GetUserFocusedWidget(0);
	if (bInModal && !ensure(ParentWidget))
	{
		return nullptr;
	}

	// Determine the position of the window so that it will spawn near the mouse, but not go off the screen.
	const FVector2f CursorPos = FSlateApplication::Get().GetCursorPos();
	InContent->SlatePrepass(SlateApplicaton.GetApplicationScale());
	const FVector2f ContentSize = InContent->GetDesiredSize();
	const FVector2f TopLeft =CursorPos - ContentSize * FPlatformApplicationMisc::GetDPIScaleFactorAtPoint(CursorPos.X, CursorPos.Y) * 0.5f;
	FSlateRect Anchor(TopLeft.X, TopLeft.Y, TopLeft.X, TopLeft.Y);
	// CalculatePopupWindowPosition applies the DPI scale to ContentSize itself.
	FVector2f AdjustedSummonLocation = FSlateApplication::Get().CalculatePopupWindowPosition(Anchor, ContentSize, true, FVector2f::ZeroVector, Orient_Horizontal);

	TSharedPtr<SWindow> Window = SNew(SWindow)
		.AutoCenter(EAutoCenter::None)
		.ScreenPosition(AdjustedSummonLocation)
		.SupportsMaximize(false)
		.SupportsMinimize(false)
		.SizingRule(ESizingRule::Autosized)
		.Title(InTitle);

	Window->SetContent(InContent);

	if (bInModal)
	{
		SlateApplicaton.AddModalWindow(Window.ToSharedRef(), ParentWidget);
		return Window;
	}

	TSharedPtr<SWindow> ParentWindow = ParentWidget.IsValid() ? SlateApplicaton.FindWidgetWindow(ParentWidget.ToSharedRef()) : nullptr;
	while (ParentWindow.IsValid() && ParentWindow->GetParentWindow().IsValid())
	{
		ParentWindow = ParentWindow->GetParentWindow();
	}

	if (ParentWindow.IsValid())
	{
		SlateApplicaton.AddWindowAsNativeChild(Window.ToSharedRef(), ParentWindow.ToSharedRef());
	}
	else
	{
		SlateApplicaton.AddWindow(Window.ToSharedRef());
	}

	// The window now has its real size, title bar included.
	FSubmitToolUtils::EnsureWindowIsInView(Window.ToSharedRef(), true);

	return Window;
}

void FSubmitToolCommandHandler::OnExitCommandPressed()
{
	UE_LOGF(LogSubmitToolDebug, Log, "OnExitCommandPressed");

	FSlateApplication& SlateApplicaton = FSlateApplication::Get();

	SlateApplicaton.CloseAllWindowsImmediately();
}

#undef LOCTEXT_NAMESPACE
