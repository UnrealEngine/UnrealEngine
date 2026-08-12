// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleEditorModule.h"
#include "DoodleEditorCommands.h"
#include "DoodleEditorStyle.h"
#include "DoodleEditorToolboxNames.h"
#include "Editor.h"
#include "EditorState/EditorStateSubsystem.h"
#include "Framework/Docking/TabManager.h"
#include "LevelEditor/DoodleLevelEditorState.h"
#include "Modules/ModuleManager.h"
#include "Styling/SlateStyleRegistry.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "Viewport/DoodleEditorToolboxViewportExtension.h"
#include "Viewport/DoodleEditorViewportIntegration.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SDoodleEditorCanvas.h"

#define LOCTEXT_NAMESPACE "DoodleEditorModule"

namespace UE::Doodle
{
namespace Private
{
namespace
{

const FLazyName LevelEditorViewportToolbarName = "LevelEditor.ViewportToolbar";
const FLazyName DebugCanvasTabId = "DoodleDebugCanvasTab";

} // Anonymous namespace
} // Private

void FEditorModule::StartupModule()
{
	FSlateStyleRegistry::RegisterSlateStyle(FEditorStyle::Get());
	FEditorCommands::Register();

	RegisterConsoleCommands();
	RegisterDebugCanvasTab();

	EditorViewportIntegration = MakeShared<FEditorViewportIntegration>();
	EditorViewportIntegration->AddExtension(Private::LevelEditorViewportToolbarName);

	ToolboxViewportExtension = MakeShared<FToolboxViewportExtension>();
	ToolboxViewportExtension->Startup();

	EditorInitializedHandle = FEditorDelegates::OnEditorInitialized.AddLambda(
		[this](double)
		{
			RegisterEditorStateTypes();
		});
	EditorPreExitHandle = FEditorDelegates::OnEditorPreExit.AddRaw(this, &FEditorModule::UnregisterEditorStateTypes);

	// If editor is already initialized, register types immediately
	if (GEditor)
	{
		RegisterEditorStateTypes();
	}
}

void FEditorModule::ShutdownModule()
{
	UnregisterEditorStateTypes();

	FEditorDelegates::OnEditorInitialized.Remove(EditorInitializedHandle);
	EditorInitializedHandle.Reset();

	FEditorDelegates::OnEditorPreExit.Remove(EditorPreExitHandle);
	EditorPreExitHandle.Reset();

	ToolboxViewportExtension->ShutDown();
	ToolboxViewportExtension.Reset();

	EditorViewportIntegration->RemoveExtension(Private::LevelEditorViewportToolbarName);
	EditorViewportIntegration->CloseAllActiveCanvases();
	EditorViewportIntegration.Reset();

	UnregisterDebugCanvasTab();
	UnregisterConsoleCommands();

	if (UToolMenus* ToolMenus = UToolMenus::TryGet())
	{
		ToolMenus->RemoveMenu(ToolboxName);
	}

	FEditorCommands::Unregister();
	FSlateStyleRegistry::UnRegisterSlateStyle(FEditorStyle::Get());
	FEditorStyle::TearDown();
}

void FEditorModule::RegisterConsoleCommands()
{
	ConsoleCommands.Add(IConsoleManager::Get().RegisterConsoleCommand(TEXT("Doodle.OpenDebugCanvas")
		, TEXT("Displays a debug canvas for the doodle")
		, FConsoleCommandDelegate::CreateRaw(this, &FEditorModule::OpenDebugCanvasTab)
		, ECVF_Default));
}

void FEditorModule::UnregisterConsoleCommands()
{
	IConsoleManager& ConsoleManager = IConsoleManager::Get();
	for (IConsoleObject* ConsoleCommand : ConsoleCommands)
	{
		ConsoleManager.UnregisterConsoleObject(ConsoleCommand);
	}
	ConsoleCommands.Empty();
}

void FEditorModule::RegisterDebugCanvasTab()
{
	FTabSpawnerEntry& TabSpawnerEntry = FGlobalTabmanager::Get()->RegisterNomadTabSpawner(Private::DebugCanvasTabId, FOnSpawnTab::CreateLambda(
		[](const FSpawnTabArgs& InArgs)->TSharedRef<SDockTab>
		{
			return SNew(SDockTab)
				[
					SNew(SEditorCanvas)
				   .OnRequestExit_Lambda([](TSharedRef<SEditorCanvas>)
					{
						if (TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(Private::DebugCanvasTabId)))
						{
							Tab->RequestCloseTab();
						}
					})
				];
		}));

	TabSpawnerEntry
		.SetDisplayName(LOCTEXT("DebugCanvasTabDisplayName", "Doodle Canvas"))
		.SetIcon(FSlateIcon(FEditorStyle::Get().GetStyleSetName(), "Icons.DebugCanvasTab"))
		.SetAutoGenerateMenuEntry(false)
		.SetMenuType(ETabSpawnerMenuType::Hidden);
}

void FEditorModule::UnregisterDebugCanvasTab()
{
	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(Private::DebugCanvasTabId);
}

void FEditorModule::OpenDebugCanvasTab()
{
	FGlobalTabmanager::Get()->TryInvokeTab(FTabId(Private::DebugCanvasTabId));
}

void FEditorModule::RegisterEditorStateTypes()
{
	if (!bEditorStateTypesRegistered)
	{
		UEditorStateSubsystem::RegisterEditorStateType<UDoodleLevelEditorState>();
		bEditorStateTypesRegistered = true;
	}
}

void FEditorModule::UnregisterEditorStateTypes()
{
	if (bEditorStateTypesRegistered)
	{
		UEditorStateSubsystem::UnregisterEditorStateType<UDoodleLevelEditorState>();
		bEditorStateTypesRegistered = false;
	}
}

} // UE::Doodle

IMPLEMENT_MODULE(UE::Doodle::FEditorModule, DoodleEditor);

#undef LOCTEXT_NAMESPACE
