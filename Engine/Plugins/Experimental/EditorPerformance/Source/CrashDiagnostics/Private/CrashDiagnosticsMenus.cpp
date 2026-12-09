// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CrashDiagnosticsMenus.h"

#include "CrashDiagnosticsAIPrompt.h"
#include "CrashDiagnosticsModule.h"
#include "CrashKnownIssuesManager.h"
#include "EditorCrashesMenuContext.h"
#include "IEditorAIPromptProvider.h"
#include "ISettingsModule.h"
#include "ToolMenus.h"
#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "EditorCrashes"

namespace UE::Editor::CrashDiagnostics
{

const FName FCrashDiagnosticsMenus::SettingsMenuName = "EditorCrashesSettings";
const FName FCrashDiagnosticsMenus::RowContextMenuName = "EditorCrashesRowContextMenu";

void FCrashDiagnosticsMenus::RegisterMenus()
{
	if (!UToolMenus::Get())
	{
		return;
	}

	RegisterSettingsMenu();
	RegisterRowContextMenu();
}

void FCrashDiagnosticsMenus::UnregisterMenus()
{
	if (UToolMenus* ToolMenus = UToolMenus::TryGet())
	{
		ToolMenus->RemoveMenu(SettingsMenuName);
		ToolMenus->RemoveMenu(RowContextMenuName);
	}
}

void FCrashDiagnosticsMenus::RegisterSettingsMenu()
{
	UToolMenu* SettingsMenu = UToolMenus::Get()->RegisterMenu(SettingsMenuName);

	FToolMenuSection& SettingsMenuSection = SettingsMenu->AddSection("Settings", LOCTEXT("Settings", "Settings"));

	SettingsMenuSection.AddEntry(
		FToolMenuEntry::InitMenuEntry("AllSettings",
			LOCTEXT("OpenSettingsText", "More Editor Performance Settings..."),
			LOCTEXT("OpenSettingsToolTip", "Open the Editor Performance Settings Tab."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([]()
				{
					FModuleManager::LoadModuleChecked<ISettingsModule>("Settings").ShowViewer("Editor", "General", "EditorPerformanceSettings");
				}),
				FCanExecuteAction()
			)));
}

void FCrashDiagnosticsMenus::RegisterRowContextMenu()
{
	UToolMenu* RowMenu = UToolMenus::Get()->RegisterMenu(RowContextMenuName);

	FToolMenuSection& FileSection = RowMenu->AddSection("CrashReportFolder");

	// FMenuBuilder drops a separator that would be the first item, so the menu shows no stray line when the AI Assistant section above is absent
	FileSection.AddSeparator(NAME_None);

	FToolUIAction CopyFullPathAction;
	CopyFullPathAction.CanExecuteAction = FToolMenuCanExecuteAction::CreateLambda([](const FToolMenuContext& InMenuContext)
	{
		const UEditorCrashesMenuContext* CrashContext = InMenuContext.FindContext<UEditorCrashesMenuContext>();
		return CrashContext && !CrashContext->CrashReportFolder.IsEmpty();
	});
	CopyFullPathAction.ExecuteAction = FToolMenuExecuteAction::CreateLambda([](const FToolMenuContext& InMenuContext)
	{
		const UEditorCrashesMenuContext* CrashContext = InMenuContext.FindContext<UEditorCrashesMenuContext>();
		if (CrashContext && !CrashContext->CrashReportFolder.IsEmpty())
		{
			FPlatformApplicationMisc::ClipboardCopy(*CrashContext->CrashReportFolder);
		}
	});
	FileSection.AddEntry(FToolMenuEntry::InitMenuEntry(
		"CopyFullPath",
		LOCTEXT("CopyFullPathText", "Copy Full Path"),
		LOCTEXT("CopyFullPathToolTip", "Copies the full path of this crash report folder."),
		FSlateIcon(FAppStyle::Get().GetStyleSetName(), "GenericCommands.Copy"),
		FToolUIActionChoice(CopyFullPathAction)));

	FToolUIAction OpenContainingFolderAction;
	OpenContainingFolderAction.CanExecuteAction = FToolMenuCanExecuteAction::CreateLambda([](const FToolMenuContext& InMenuContext)
	{
		const UEditorCrashesMenuContext* CrashContext = InMenuContext.FindContext<UEditorCrashesMenuContext>();
		return CrashContext && CrashContext->bCrashReportFolderExists;
	});
	OpenContainingFolderAction.ExecuteAction = FToolMenuExecuteAction::CreateLambda([](const FToolMenuContext& InMenuContext)
	{
		// Tested again because the folder can be deleted while the menu is open
		const UEditorCrashesMenuContext* CrashContext = InMenuContext.FindContext<UEditorCrashesMenuContext>();
		if (CrashContext && FPaths::DirectoryExists(CrashContext->CrashReportFolder))
		{
			FPlatformProcess::ExploreFolder(*CrashContext->CrashReportFolder);
		}
	});
	FileSection.AddEntry(FToolMenuEntry::InitMenuEntry(
		"OpenContainingFolder",
		LOCTEXT("OpenContainingFolderText", "Open Containing Folder"),
		LOCTEXT("OpenContainingFolderToolTip", "Opens this crash report folder."),
		FSlateIcon(FAppStyle::Get().GetStyleSetName(), "Icons.FolderOpen"),
		FToolUIActionChoice(OpenContainingFolderAction)));

	FToolMenuSection& KnownIssuesSection = RowMenu->AddSection("KnownIssues");
	KnownIssuesSection.AddSeparator(NAME_None);

	FToolUIAction QueryKnownIssuesAction;
	QueryKnownIssuesAction.CanExecuteAction = FToolMenuCanExecuteAction::CreateLambda([](const FToolMenuContext& InMenuContext)
	{
		const UEditorCrashesMenuContext* CrashContext = InMenuContext.FindContext<UEditorCrashesMenuContext>();
		return CrashContext && CrashContext->bCanQueryKnownIssues;
	});
	QueryKnownIssuesAction.ExecuteAction = FToolMenuExecuteAction::CreateLambda([](const FToolMenuContext& InMenuContext)
	{
		using namespace UE::Editor::DataStorage;

		const UEditorCrashesMenuContext* CrashContext = InMenuContext.FindContext<UEditorCrashesMenuContext>();
		ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		FCrashDiagnosticsModule* Module = FCrashDiagnosticsModule::Get();
		if (CrashContext && DataStorage && Module && DataStorage->IsRowAvailable(CrashContext->CrashRow))
		{
			Module->GetKnownIssuesManager().QueryKnownIssues(*DataStorage, CrashContext->CrashRow, ECrashKnownIssuesQueryTrigger::UserRequest);
		}
	});
	KnownIssuesSection.AddEntry(FToolMenuEntry::InitMenuEntry(
		"QueryKnownIssues",
		LOCTEXT("QueryKnownIssuesText", "Search for Known Issues"),
		LOCTEXT("QueryKnownIssuesToolTip", "Searches for the known issues linked to this crash."),
		FSlateIcon(FAppStyle::Get().GetStyleSetName(), "Icons.Search"),
		FToolUIActionChoice(QueryKnownIssuesAction)));
}

void FCrashDiagnosticsMenus::AddAIPromptEntries(UToolMenu& InMenu)
{
	IEditorAIPromptProvider* AIPrompts = IEditorAIPromptProvider::Get();
	if (!AIPrompts)
	{
		return;
	}

	TSharedRef<FEditorAIPromptEntry> AnalyzeCrash = MakeShared<FEditorAIPromptEntry>();
	AnalyzeCrash->Name = "AnalyzeCrash";
	AnalyzeCrash->Label = LOCTEXT("AnalyzeCrashText", "Analyze Crash");
	AnalyzeCrash->ToolTip = LOCTEXT("AnalyzeCrashToolTip", "Ask the AI Assistant about this crash.");
	AnalyzeCrash->Icon = FSlateIcon(FAppStyle::Get().GetStyleSetName(), "Icons.Audit");
	AnalyzeCrash->OnCanExecute = [](const FToolMenuContext& InMenuContext)
	{
		const UEditorCrashesMenuContext* CrashContext = InMenuContext.FindContext<UEditorCrashesMenuContext>();
		return CrashContext && CrashContext->bCanAnalyzeCrash;
	};
	AnalyzeCrash->OnBuildRequest = [](const FToolMenuContext& InMenuContext) -> FEditorAIPromptRequest
	{
		const UEditorCrashesMenuContext* CrashContext = InMenuContext.FindContext<UEditorCrashesMenuContext>();
		return CrashContext ? AIPrompt::MakeAnalyzeCrashRequest(CrashContext->CrashRow) : FEditorAIPromptRequest{};
	};

	AIPrompts->AddMenuEntry(InMenu, AnalyzeCrash);
}

}

#undef LOCTEXT_NAMESPACE
