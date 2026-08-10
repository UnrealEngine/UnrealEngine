// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestHubMainFrame.h"

#include "Editor.h"
#include "Features/IModularFeatures.h"
#include "Framework/Docking/TabManager.h"
#include "Interfaces/IMainFrameModule.h"
#include "Logging/LogMacros.h"
#include "Modules/ModuleManager.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"

DEFINE_LOG_CATEGORY_STATIC(LogModularTestHubFrame, Log, All);

FModularTestHubMainFrame::FModularTestHubMainFrame(const FText& InWindowTitle)
	: WindowTitle(InWindowTitle)
{
	IModularFeatures::Get().RegisterModularFeature(IEditorMainFrameProvider::GetModularFeatureName(), this);
}

FModularTestHubMainFrame::~FModularTestHubMainFrame()
{
	IModularFeatures::Get().UnregisterModularFeature(IEditorMainFrameProvider::GetModularFeatureName(), this);
}

TSharedPtr<SWindow> FModularTestHubMainFrame::CreateFrameWithRunnerTab()
{
	// The frame's show path asserts the LevelEditor module is loaded even though its tab never spawns here.
	FModuleManager::Get().LoadModuleChecked(TEXT("LevelEditor"));

	FModuleManager::Get().LoadModuleChecked<IMainFrameModule>("MainFrame").CreateDefaultMainFrame(false, false);

	// Showing the frame queues a restore of the user's previously open asset editors; a test host wants none of that.
	if (GEditor != nullptr)
	{
		GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->SetAutoRestoreAndDisableSavingOverride(false);
	}

	const TSharedPtr<SWindow> RootWindow = FGlobalTabmanager::Get()->GetRootWindow();
	if (!RootWindow.IsValid())
	{
		UE_LOGF(LogModularTestHubFrame, Error, "Main frame creation produced no root window.");
		return nullptr;
	}

	const TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout("ModularTestHub_Layout_v1.0")
		->AddArea
		(
			FTabManager::NewPrimaryArea()
			->Split
			(
				FTabManager::NewStack()
				->SetSizeCoefficient(1.0f)
				->AddTab("ModularTestRunnerWindow", ETabState::OpenedTab)
			)
		);

	const TSharedPtr<SWidget> Content = FGlobalTabmanager::Get()->RestoreFrom(Layout, RootWindow, /*bEmbedTitleAreaContent=*/false, EOutputCanBeNullptr::Never);
	if (!Content.IsValid())
	{
		UE_LOGF(LogModularTestHubFrame, Error, "Main frame layout restore produced no content.");
		return nullptr;
	}

	// A missing spawner restores as a placeholder tab rather than failing, so only a live runner tab proves the layout.
	if (!FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId("ModularTestRunnerWindow")).IsValid())
	{
		UE_LOGF(LogModularTestHubFrame, Error, "The runner tab spawner is not registered; the runner UI plugin did not load.");
		return nullptr;
	}

	RootWindow->SetContent(Content.ToSharedRef());

	return RootWindow;
}

bool FModularTestHubMainFrame::IsRequestingMainFrameControl() const
{
	return true;
}

FMainFrameWindowOverrides FModularTestHubMainFrame::GetDesiredWindowConfiguration() const
{
	FMainFrameWindowOverrides Overrides;
	Overrides.WindowTitle = WindowTitle;
	Overrides.WindowSize = FVector2D(1280.0f, 900.0f);
	Overrides.bEmbedTitleAreaContent = false;
	Overrides.bInitiallyMaximized = false;

	return Overrides;
}

TSharedRef<SWidget> FModularTestHubMainFrame::CreateMainFrameContentWidget() const
{
	// Content lands after the frame exists; the runner tab needs the seeded root window to dock into.
	return SNullWidget::NullWidget;
}
