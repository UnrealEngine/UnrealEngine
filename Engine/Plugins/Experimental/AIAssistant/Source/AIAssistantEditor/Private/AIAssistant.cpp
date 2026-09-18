// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistant.h"

#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/ConfigCacheIni.h"
#include "Slate/SceneViewport.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"
#include "Templates/UnrealTemplate.h"

#include "AIAssistantCommands.h"
#include "AIAssistantCurrentConfig.h"
#include "AIAssistantHostServices.h"
#include "AIAssistantInputProcessor.h"
#include "AIAssistantLog.h"
#include "AIAssistantSlateQuerier.h"
#include "AIAssistantStyle.h"
#include "AIAssistantWebBrowser.h"
#include "AIAssistantFileLockManager.h"
#include "ToolsetRegistry/Private/ToolsetRegistry/EngineDelegatesCompatibility.h"

#define LOCTEXT_NAMESPACE "FAIAssistantModule"


//
// Statics
//


static const FName AIAssistantTabName("AIAssistant");


//
// FAIAssistantModule
//

/*virtual*/ void FAIAssistantModule::StartupModule()
{
	UE::AIAssistant::FCurrentConfig::FConstructorArgs CurrentConfigArgs;
	CurrentConfigArgs.ConfigIniFilename = GEditorIni;
	CurrentConfig = MakeShared<UE::AIAssistant::FCurrentConfig>(CurrentConfigArgs);
	if (!CurrentConfig->IsEnabled()) return;

	FAIAssistantStyle::Initialize();
	FAIAssistantStyle::ReloadTextures();
	
	FAIAssistantCommands::Register();

	PluginCommands = MakeShareable(new FUICommandList);

	PluginCommands->MapAction(
		FAIAssistantCommands::Get().OpenAIAssistantTab,
		FExecuteAction::CreateRaw(this, &FAIAssistantModule::OnOpenPluginTab),
		FCanExecuteAction());

	PluginCommands->MapAction(
		FAIAssistantCommands::Get().SummonAIAssistantTab,
		FExecuteAction::CreateRaw(this, &FAIAssistantModule::OnTogglePluginTabBasedOnCursorLocation),
		FCanExecuteAction());

	PluginCommands->MapAction(
		FAIAssistantCommands::Get().AISlateQueryCommand,
		FExecuteAction::CreateRaw(this, &FAIAssistantModule::OnSlateQuery),
		FCanExecuteAction());


	UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FAIAssistantModule::RegisterMenus));

	ToolMenuPrompts.Register();


	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(AIAssistantTabName, FOnSpawnTab::CreateRaw(this, &FAIAssistantModule::OnSpawnPluginTab))
		.SetDisplayName(LOCTEXT("FAIAssistantTabTitle", "AI Assistant"))
		.SetMenuType(ETabSpawnerMenuType::Hidden)
		.SetIcon(FSlateIcon("AIAssistantStyle","AIAssistant.OpenPluginWindow"))
		// Sidebar tabs stil cause some issue with the panel drawer
		.SetCanSidebarTab(false);


	InputProcessor = MakeShared<FAIAssistantInputProcessor>(PluginCommands);

	auto SetupWhenEditorIsReady = [this]()
		{
			RegisterStatusBarPanelDrawerSummon();
			UE::AIAssistant::FFileLockManager::RegisterWithEditor();
		};
	if (GEditor)
	{
		SetupWhenEditorIsReady();
	}
	else
	{
		FSimpleMulticastDelegate& OnPostEngineInit = FOnPostEngineInit<FCoreDelegates>::Get();
		OnPostEngineInitHandle = UE::ToolsetRegistry::FDelegateHandleRaii::Create(
			OnPostEngineInit, OnPostEngineInit.AddLambda(MoveTemp(SetupWhenEditorIsReady)));
	}

	// Some scenarios, like commandlets, don't have slate initialized
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().RegisterInputPreProcessor(InputProcessor);
	}
}


/*virtual*/ void FAIAssistantModule::ShutdownModule()
{
	if (!CurrentConfig->IsEnabled()) return;
	
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(InputProcessor);
	}

	UnregisterStatusBarPanelDrawerSummon();
	InputProcessor.Reset();


	ToolMenuPrompts.Unregister();

	UToolMenus::UnRegisterStartupCallback(this);

	UToolMenus::UnregisterOwner(this);

	FAIAssistantStyle::Shutdown();

	FAIAssistantCommands::Unregister();
	
	UE::AIAssistant::FFileLockManager::UnregisterFromEditor();

	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(AIAssistantTabName);
}

void FAIAssistantModule::EnsureAssistantPanelOpen()
{
	FGlobalTabmanager::Get()->TryInvokeTab(AIAssistantTabName);
}

void FAIAssistantModule::OnOpenPluginTab()
{
	EnsureAssistantPanelOpen();
}

void FAIAssistantModule::OnTogglePluginTabBasedOnCursorLocation()
{
	InvokeAssistantInPanelDrawer(UE::AIAssistant::SlateQuerier::GetWidgetPathUnderCursor(), /*bToggle*/ true);
}

void FAIAssistantModule::OnOpenPluginTab(const FWidgetPath& InWidgetPath)
{
	InvokeAssistantInPanelDrawer(InWidgetPath, /*bToggle*/ false);
}

void FAIAssistantModule::InvokeAssistantInPanelDrawer(const FWidgetPath& InWidgetPath, bool bToggle)
{
	if (!InWidgetPath.IsValid())
	{
		// No window under the cursor to target a panel drawer in - open the assistant as a standalone tab.
		EnsureAssistantPanelOpen();
		return;
	}

	const TSharedRef<SWindow> HoveredWindow = InWidgetPath.GetWindow();

	TSharedPtr<FTabManager> TabManager = FGlobalTabmanager::Get()->GetSubTabManagerForWindow(HoveredWindow);
	if (!TabManager)
	{
		TabManager = FGlobalTabmanager::Get();
	}


	TSharedPtr<SDockTab> AIAssistantTab;
	if (bToggle)
	{
		AIAssistantTab = TabManager->TryToggleTabInPanelDrawer(AIAssistantTabName, HoveredWindow);
	}
	else
	{
		AIAssistantTab = TabManager->TryOpenTabInPanelDrawer(AIAssistantTabName, HoveredWindow);
	}

	if (!AIAssistantTab)
	{
		EnsureAssistantPanelOpen();
	}
}

void FAIAssistantModule::OnSlateQuery()
{
	UEditorEngine* EditorEngine = Cast<UEditorEngine>(GEngine);
	if (EditorEngine && EditorEngine->IsPlayingSessionInEditor())
	{
		// PIE is currently active
		if (GEngine->GameViewport)
		{
			FSceneViewport* SceneViewport = GEngine->GameViewport->GetGameViewport();
			if (SceneViewport)
			{
				if (SceneViewport->HasMouseCapture())
				{
					// If mouse is currently captured by PIE, do nothing.
					return;
				}
			}
		}
	}

	FWidgetPath WidgetPath = UE::AIAssistant::SlateQuerier::GetWidgetPathUnderCursor();
	if (WidgetPath.IsValid())
	{
		OnOpenPluginTab(WidgetPath);
		// OnOpenPluginTab can silently fail in contexts that don't support the AI Assistant tab
		// (e.g. the UEFN widget editor). Guard against proceeding with a null browser widget.
		if (!GetAIAssistantWebBrowserWidget().IsValid())
		{
			UE_LOGF(
				LogAIAssistant, Warning, "Cannot query UI: AI Assistant tab failed to open.");
			return;
		}
		UE::AIAssistant::SlateQuerier::QueryAIAssistantAboutSlateWidget(WidgetPath);
	}
}


TSharedPtr<SAIAssistantWebBrowser> FAIAssistantModule::GetAIAssistantWebBrowserWidget()
{
	return AIAssistantWebBrowserWidget;
}


void FAIAssistantModule::ShowContextMenu(const FString& SelectedString, const FVector2f& ClientLocation) const
{
	if (!AIAssistantWebBrowserWidget.IsValid())
	{
		return;
	}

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
		UToolMenu* Menu = UToolMenus::Get()->ExtendMenu("MainFrame.MainMenu.Window");

		FToolMenuSection& Section = Menu->AddSection("Assistance", LOCTEXT("AIAssistantMenuSection_Label", "Assistance"), FToolMenuInsert("GetContent", EToolMenuInsertType::Before));

		Section.AddMenuEntryWithCommandList(FAIAssistantCommands::Get().OpenAIAssistantTab, PluginCommands, TAttribute<FText>(), TAttribute<FText>(), FSlateIcon("AIAssistantStyle", "AIAssistant.OpenPluginWindow"));
	}

}

void FAIAssistantModule::RegisterStatusBarPanelDrawerSummon()
{
	if (GEditor)
	{
		// Load the module in case it wasn't yet loaded
		FModuleManager::Get().LoadModuleChecked(TEXT("StatusBar"));
		if (UStatusBarSubsystem* StatusBarSubsystem = GEditor->GetEditorSubsystem<UStatusBarSubsystem>())
		{
			StatusBarPanelDrawerSummonHandle = StatusBarSubsystem->RegisterPanelDrawerSummon(
				UStatusBarSubsystem::FRegisterPanelDrawerSummonDelegate::FDelegate::CreateRaw(this, &FAIAssistantModule::GenerateStatusBarPanelDrawerSummon)
			);
		}
	}
}

void FAIAssistantModule::UnregisterStatusBarPanelDrawerSummon()
{
	if (GEditor)
	{
		if (UStatusBarSubsystem* StatusBarSubsystem = GEditor->GetEditorSubsystem<UStatusBarSubsystem>())
		{
			StatusBarSubsystem->UnregisterPanelDrawerSummon(StatusBarPanelDrawerSummonHandle);
		}
	}
}

void FAIAssistantModule::GenerateStatusBarPanelDrawerSummon(TArray<UStatusBarSubsystem::FTabIdAndButtonLabel>& OutTabIdsAndLabels, const TSharedRef<SDockTab>& InParentTab) const
{
	// Don't offer "Ask AI" on the AI tab's own status bar.
	if (InParentTab->GetLayoutIdentifier().TabType == AIAssistantTabName)
	{
		return;
	}

	OutTabIdsAndLabels.Emplace(AIAssistantTabName, LOCTEXT("StatusBarSummonAI", "Ask AI"));
}

TSharedRef<SDockTab> FAIAssistantModule::OnSpawnPluginTab(const FSpawnTabArgs& SpawnTabArgs)
{
	TSharedRef<SDockTab> DockTabWidget = SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		.OnTabClosed_Lambda(
			[this](TSharedRef<SDockTab>) -> void
			{
				AIAssistantWebBrowserWidget.Reset();
			});

	// Work around for the web browser drawing out of bounds while doing the on demand clipping
	AIAssistantWebBrowserWidget = SNew(SAIAssistantWebBrowser)
		.Clipping(EWidgetClipping::ClipToBounds)
		.CurrentConfig(CurrentConfig)
		.HostServices(UE::AIAssistant::CreateEditorWebApplicationHostServices());

	DockTabWidget->SetContent(AIAssistantWebBrowserWidget.ToSharedRef());

	return DockTabWidget;
}


#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FAIAssistantModule, AIAssistantEditor)
