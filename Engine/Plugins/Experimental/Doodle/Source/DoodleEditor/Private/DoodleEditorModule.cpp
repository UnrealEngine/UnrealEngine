// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleEditorModule.h"
#include "DoodleEditorCommands.h"
#include "DoodleEditorStyle.h"
#include "DoodleEditorToolboxNames.h"
#include "Editor.h"
#include "EditorState/EditorStateSubsystem.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "LevelEditor/DoodleLevelEditorState.h"
#include "LevelEditor/DoodleWorldBookmarkColumn.h"
#include "LevelEditor/DoodleWorldBookmarkShareTarget.h"
#include "Modules/ModuleManager.h"
#include "Share/Clipboard/DoodleEditorClipboardShareTarget.h"
#include "Share/DoodleEditorSaveShareTarget.h"
#include "Share/DoodleEditorShareTargetRegistry.h"
#include "Styling/SlateStyleRegistry.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "Viewport/DoodleEditorViewportIntegration.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SDoodleEditorCanvas.h"
#include "WorldBookmark/IWorldBookmarkModule.h"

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

	EditorInitializedHandle = FEditorDelegates::OnEditorInitialized.AddLambda(
		[this](double)
		{
			RegisterEditorStateTypes();
			RegisterWorldBookmarkColumn();
		});
	EditorPreExitHandle = FEditorDelegates::OnEditorPreExit.AddRaw(this, &FEditorModule::OnEditorPreExit);

	RegisterShareTargets();

	// If editor is already initialized, register types immediately
	if (GEditor)
	{
		RegisterEditorStateTypes();
		RegisterWorldBookmarkColumn();
	}
}

void FEditorModule::ShutdownModule()
{
	FEditorDelegates::OnEditorInitialized.Remove(EditorInitializedHandle);
	EditorInitializedHandle.Reset();

	FEditorDelegates::OnEditorPreExit.Remove(EditorPreExitHandle);
	EditorPreExitHandle.Reset();

	UnregisterEditorStateTypes();
	UnregisterWorldBookmarkColumn();
	UnregisterShareTargets();

	if (IsEngineExitRequested())
	{
		FShareTargetRegistry::TearDown();
	}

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

void FEditorModule::OnEditorPreExit()
{
	UnregisterEditorStateTypes();
	UnregisterWorldBookmarkColumn();
	FShareTargetRegistry::TearDown();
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
	if (const TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->TryInvokeTab(FTabId(Private::DebugCanvasTabId)))
	{
		// Manually set keyboard focus. Otherwise, the user has to click on the canvas for keyboard shortcuts to work
		FSlateApplication& SlateApplication = FSlateApplication::Get();
		SlateApplication.SetUserFocus(SlateApplication.GetUserIndexForKeyboard(), Tab->GetContent(), EFocusCause::SetDirectly);
	}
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

void FEditorModule::RegisterShareTargets()
{
	FShareTargetRegistry& Registry = FShareTargetRegistry::Get();
	ShareTargetHandles =
		{
			Registry.RegisterShareTarget<FShareTargetWorldBookmark>(),
			Registry.RegisterShareTarget<FShareTargetClipboard>(),
			Registry.RegisterShareTarget<FShareTargetSaveAsPNG>(),
			Registry.RegisterShareTarget<FShareTargetSaveAsTexture2D>(),
		};
}

void FEditorModule::UnregisterShareTargets()
{
	if (FShareTargetRegistry* const Registry = FShareTargetRegistry::TryGet())
	{
		for (const FShareTargetHandle& Handle : ShareTargetHandles)
		{
			Registry->UnregisterShareTarget(Handle);
		}
	}
	ShareTargetHandles.Reset();
}

void FEditorModule::RegisterWorldBookmarkColumn()
{
	if (!bWorldBookmarkColumnRegistered)
	{
		if (UE::WorldBookmark::IWorldBookmarkModule* WorldBookmarkModule = UE::WorldBookmark::LoadWorldBookmarkModule())
		{
			WorldBookmarkModule->RegisterColumn(MakeWorldBookmarkColumnEntry());
			bWorldBookmarkColumnRegistered = true;
		}
	}
}

void FEditorModule::UnregisterWorldBookmarkColumn()
{
	if (bWorldBookmarkColumnRegistered)
	{
		if (UE::WorldBookmark::IWorldBookmarkModule* WorldBookmarkModule = UE::WorldBookmark::GetWorldBookmarkModule())
		{
			WorldBookmarkModule->UnregisterColumn(GetWorldBookmarkColumnId());
		}
		bWorldBookmarkColumnRegistered = false;
	}
}

} // UE::Doodle

IMPLEMENT_MODULE(UE::Doodle::FEditorModule, DoodleEditor);

#undef LOCTEXT_NAMESPACE
