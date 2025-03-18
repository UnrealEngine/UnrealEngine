// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkHubApplication.h"

#include "LiveLinkHubCreatorAppMode.h"
#include "Misc/EngineBuildSettings.h"
#include "StatusBarSubsystem.h"
#include "Toolkits/AssetEditorToolkitMenuContext.h"
#include "ToolMenus.h"
#include "UI/Widgets/SApplicationModeSwitcher.h"
#include "WorkflowOrientedApp/ApplicationMode.h"
#include "WorkflowOrientedApp/WorkflowTabManager.h"

#if !UE_BUILD_SHIPPING
#	if WITH_UNREAL_TARGET_DEVELOPER_TOOLS
#		include "ISessionFrontendModule.h"
#	endif
#	include "ISlateReflectorModule.h"
#endif

#define LOCTEXT_NAMESPACE "LiveLinkHubApplication"

FLiveLinkHubApplication::FLiveLinkHubApplication()
	: FLiveLinkHubApplicationBase()
{
	LayoutIni = TEXT("LiveLinkHubLayout");

	// We set an extender here and collect toolbar widgets 
	TSharedPtr<FExtender> Extender = MakeShared<FExtender>();
	Extender->AddToolBarExtension(
		"Asset",
		EExtensionHook::Before,
		GetToolkitCommands(),
		FToolBarExtensionDelegate::CreateRaw(this, &FLiveLinkHubApplication::AddToolbarExtenders)
	);

	AddToolbarExtender(Extender);
}

void FLiveLinkHubApplication::AddToolbarExtenders(FToolBarBuilder&)
{
	if (TSharedPtr<FApplicationMode> Mode = GetCurrentModePtr())
	{
		TArray<TSharedRef<SWidget>> Widgets = StaticCastSharedPtr<FLiveLinkHubApplicationMode>(GetCurrentModePtr())->GetToolbarWidgets();

		for (const TSharedRef<SWidget>& Widget : Widgets)
		{
			AddToolbarWidget(Widget);
		}
	}
}

void FLiveLinkHubApplication::AddLiveLinkHubApplicationMode(FName ModeName, TSharedRef<FLiveLinkHubApplicationMode> Mode)
{
	CachedModeInfo.Add(ModeName, FLiveLinkHubAppModeInfo{ Mode->GetModeIcon(), Mode->GetDisplayName()});

	TabManager->AddLocalWorkspaceMenuItem(Mode->GetWorkspaceMenuCategory());

	AddApplicationMode(ModeName, MoveTemp(Mode));
}

void FLiveLinkHubApplication::PushTabFactories(const FWorkflowAllowedTabSet& FactorySetToPush, TSharedPtr<FLiveLinkHubApplicationMode> ApplicationMode)
{
	check(TabManager.IsValid());

	for (auto FactoryIt = FactorySetToPush.CreateConstIterator(); FactoryIt; ++FactoryIt)
	{
		FactoryIt.Value()->RegisterTabSpawner(TabManager.ToSharedRef(), ApplicationMode.Get());
	}
}

void FLiveLinkHubApplication::AddApplicationMode(FName ModeName, TSharedRef<FApplicationMode> Mode)
{
	// Register tabs for a mode once it's registered so that other modes have access to that tab.
	Mode->RegisterTabFactories(TabManager);
	FWorkflowCentricApplication::AddApplicationMode(ModeName, MoveTemp(Mode));
}

void FLiveLinkHubApplication::SetCurrentMode(FName NewMode)
{
	// Behaves like FWorkflowCentricApplication, but does not clear or add tab spawners, allowing us to share tabs between modes.
	const bool bModeAlreadyActive = CurrentAppModePtr.IsValid() && (NewMode == CurrentAppModePtr->GetModeName());

	if (!bModeAlreadyActive)
	{
		check(TabManager.IsValid());

		const TSharedPtr<FApplicationMode> NewModePtr = GetApplicationModeList().FindRef(NewMode);

		LayoutExtenders.Reset();

		if (NewModePtr.IsValid())
		{
			if (NewModePtr->LayoutExtender.IsValid())
			{
				LayoutExtenders.Add(NewModePtr->LayoutExtender);
			}
			
			// Deactivate the old mode
			if (CurrentAppModePtr.IsValid())
			{
				CurrentAppModePtr->PreDeactivateMode();
				CurrentAppModePtr->DeactivateMode(TabManager);
				RemoveToolbarExtender(CurrentAppModePtr->GetToolbarExtender());
				RemoveAllToolbarWidgets();
			}

			CurrentAppModePtr = NewModePtr;

			// Activate the new layout
			const TSharedRef<FTabManager::FLayout> NewLayout = CurrentAppModePtr->ActivateMode(TabManager);
			RestoreFromLayout(NewLayout);

			// Give the new mode a chance to do init
			CurrentAppModePtr->PostActivateMode();

			AddToolbarExtender(NewModePtr->GetToolbarExtender());
			RegenerateMenusAndToolbars();
		}
	}

	AppModeChangedDelegate.Broadcast(NewMode);
}

TOptional<FLiveLinkHubAppModeInfo> FLiveLinkHubApplication::GetModeInfo(FName Mode) const
{
	TOptional<FLiveLinkHubAppModeInfo> ModeInfo;

	if (const FLiveLinkHubAppModeInfo* InfoPtr = CachedModeInfo.Find(Mode))
	{
		ModeInfo = *InfoPtr;
	}

	return ModeInfo;
}

TArray<FName> FLiveLinkHubApplication::GetApplicationModes() const
{
	TArray<FName> ApplicationModeNames;
	CachedModeInfo.GenerateKeyArray(ApplicationModeNames);
	return ApplicationModeNames;
}

UToolMenu* FLiveLinkHubApplication::GenerateCommonActionsToolbar(FToolMenuContext& MenuContext)
{
	UToolMenus* ToolMenus = UToolMenus::Get();
	FName ToolBarName = "AssetEditorToolbar.CommonActions";

	UToolMenu* FoundMenu = ToolMenus->FindMenu(ToolBarName);

	if (!FoundMenu || !FoundMenu->IsRegistered())
	{
		FoundMenu = ToolMenus->RegisterMenu(ToolBarName, NAME_None, EMultiBoxType::SlimHorizontalToolBar);
		FoundMenu->StyleName = "AssetEditorToolbar";

		FToolMenuSection& Section = FoundMenu->AddSection("CommonActions");

		Section.AddEntry(FToolMenuEntry::InitWidget("AppModeSwitcher", SNew(SApplicationModeSwitcher), LOCTEXT("AppModeSwitcherLabel", "ApplicationMode Switcher")));
		Section.AddSeparator(NAME_None);
	}

	return ToolMenus->GenerateMenu(ToolBarName, MenuContext);
}

void FLiveLinkHubApplication::RegisterFileMenu(UToolMenu* Menu)
{
	UToolMenu* FileMenu = Menu->AddSubMenu(
			"MainMenu",
			NAME_None,
			FLiveLinkHubApplicationMode::FileMenuExtensionPoint, // Prevents showing other submenus that would've been registered to File, which we don't care about.
			LOCTEXT("FileMenu", "File"),
			FText::GetEmpty()
		);
	
	FToolMenuSection& FileAssetSection = FileMenu->AddSection("FileOpen", LOCTEXT("FileOpenHeading", "Open"), FToolMenuInsert(NAME_None, EToolMenuInsertType::First));

	{
		FileAssetSection.AddMenuEntry(FLiveLinkHubCommands::Get().NewConfig);
		FileAssetSection.AddMenuEntry(FLiveLinkHubCommands::Get().OpenConfig);
	}

	FToolMenuSection& OpenAssetSection = FileMenu->AddSection("FileSave", LOCTEXT("FileSaveHeading", "Save"), FToolMenuInsert("FileOpen", EToolMenuInsertType::After));
	{
		OpenAssetSection.AddMenuEntry(FLiveLinkHubCommands::Get().SaveConfig);
		OpenAssetSection.AddMenuEntry(FLiveLinkHubCommands::Get().SaveConfigAs);
	}
}

void FLiveLinkHubApplication::RegisterMainMenu()
{
	static const FName MainMenuName("MainFrame.MainMenu");
	UToolMenus* ToolMenus = UToolMenus::Get();

	if (ToolMenus->IsMenuRegistered(MainMenuName))
	{
		return;
	}

	UToolMenu* MenuBar = ToolMenus->RegisterMenu(MainMenuName, NAME_None, EMultiBoxType::MenuBar);
	MenuBar->StyleName = FName("WindowMenuBar");

	RegisterFileMenu(MenuBar);

	const bool bShowDevTools = FParse::Param(FCommandLine::Get(), TEXT("Development"))
		|| FEngineBuildSettings::IsInternalBuild();

	if (bShowDevTools)
	{
		UToolMenu* ToolsEntry = MenuBar->AddSubMenu(
			"MainMenu",
			NAME_None,
			"Tools",
			LOCTEXT("ToolsMenu", "Tools"),
			FText::GetEmpty()
		);

		ToolsEntry->AddDynamicSection(NAME_None, FNewSectionConstructChoice{FNewToolMenuDelegateLegacy::CreateRaw(this, &FLiveLinkHubApplication::CreateToolsMenu)});
	}

	UToolMenu* WindowEntry = MenuBar->AddSubMenu(
		"MainMenu",
		NAME_None,
		"Window",
		LOCTEXT("WindowMenu", "Window"),
		FText::GetEmpty()
	);

	UToolMenu* HelpEntry = MenuBar->AddSubMenu(
		"MainMenu",
		NAME_None,
		"Help",
		LOCTEXT("HelpMenu", "Help"),
		FText::GetEmpty()
	);

	FToolMenuEntry OpenLogsFolderEntry = FToolMenuEntry::InitMenuEntry(FLiveLinkHubCommands::Get().OpenLogsFolder, TAttribute<FText>(), TAttribute<FText>(), FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.FolderOpen"));
	HelpEntry->AddMenuEntry(NAME_None, OpenLogsFolderEntry);

	WindowEntry->AddDynamicSection(NAME_None, FNewSectionConstructChoice{FNewToolMenuDelegateLegacy::CreateRaw(this, &FLiveLinkHubApplication::FillWindowMenu)});
}

void FLiveLinkHubApplication::CreateToolsMenu(FMenuBuilder& MenuBuilder, UToolMenu*) const
{
#if !UE_BUILD_SHIPPING
	MenuBuilder.BeginSection("Development", LOCTEXT("DevelopmentHeader", "Development"));

#if WITH_UNREAL_TARGET_DEVELOPER_TOOLS
	MenuBuilder.AddMenuEntry(
		LOCTEXT("FileMenu_Development_AutomationTools", "Automation Tools"),
		FText(),
		FSlateIcon(),
		FExecuteAction::CreateStatic([]()
			{
				ISessionFrontendModule& SessionFrontend =
					FModuleManager::LoadModuleChecked<ISessionFrontendModule>("SessionFrontend");
				SessionFrontend.InvokeSessionFrontend(FName("AutomationPanel"));
			})
	);
#endif // #if WITH_UNREAL_TARGET_DEVELOPER_TOOLS
	MenuBuilder.AddMenuEntry(
		LOCTEXT("FileMenu_Development_WidgetReflector", "Widget Reflector"),
		FText(),
		FSlateIcon(),
		FExecuteAction::CreateStatic([]()
			{
				ISlateReflectorModule& SlateReflector =
					FModuleManager::LoadModuleChecked<ISlateReflectorModule>("SlateReflector");
				SlateReflector.DisplayWidgetReflector();
			})
	);
	MenuBuilder.EndSection();

#endif /*UE_BUILD_SHIPPING*/
}

void FLiveLinkHubApplication::FillWindowMenu(FMenuBuilder& MenuBuilder, UToolMenu*)
{
	GetTabManager()->PopulateLocalTabSpawnerMenu(MenuBuilder);
}

UE::Editor::Toolbars::ECreateStatusBarOptions FLiveLinkHubApplication::GetStatusBarCreationOptions() const
{
	return UE::Editor::Toolbars::ECreateStatusBarOptions::HideContentBrowser | UE::Editor::Toolbars::ECreateStatusBarOptions::HideSourceControl;
}

TSharedPtr<SWidget> FLiveLinkHubApplication::CreateMenuBar(const TSharedPtr<FTabManager>& InTabManager, const FName InMenuName, FToolMenuContext& InToolMenuContext)
{
	RegisterMainMenu();

	InToolMenuContext.AppendCommandList(GetToolkitCommands());

	USlateTabManagerContext* ContextObject = NewObject<USlateTabManagerContext>();
	ContextObject->TabManager = TabManager;
	InToolMenuContext.AddObject(ContextObject);

	// Create the menu bar
	TSharedRef<SWidget> MenuBarWidget = UToolMenus::Get()->GenerateWidget(InMenuName, InToolMenuContext);
	if (MenuBarWidget != SNullWidget::NullWidget)
	{
		// Tell tab-manager about the multi-box for platforms with a global menu bar
		TSharedRef<SMultiBoxWidget> MultiBoxWidget = StaticCastSharedRef<SMultiBoxWidget>(MenuBarWidget);
		TabManager->SetMenuMultiBox(ConstCastSharedRef<FMultiBox>(MultiBoxWidget->GetMultiBox()), MultiBoxWidget);
	}

	return SNullWidget::NullWidget;
}

FText FLiveLinkHubApplication::GetToolkitName() const
{
	return LOCTEXT("LiveLinkHubLabel", "Live Link Hub");
}

#undef LOCTEXT_NAMESPACE /*LiveLinkHubApplication*/
