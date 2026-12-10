// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModularTestHubMainFrame.h"

#include "Features/IModularFeatures.h"
#include "Framework/Docking/TabManager.h"
#include "GenericPlatform/GenericApplication.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Logging/LogMacros.h"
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

TSharedPtr<SWindow> FModularTestHubMainFrame::InstallRunnerTab()
{
	const TSharedPtr<SWindow> RootWindow = FGlobalTabmanager::Get()->GetRootWindow();
	if (!RootWindow.IsValid())
	{
		UE_LOGF(LogModularTestHubFrame, Error, "EditorInit produced no root window.");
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

	// A game scope boots behind the launching shell (its splash spent the process's foreground grant), so signal readiness instead of stealing focus.
	if (!FPlatformApplicationMisc::IsThisApplicationForeground())
	{
		RootWindow->DrawAttention(FWindowDrawAttentionParameters(EWindowDrawAttentionRequestType::UntilActivated));
	}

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
	Overrides.bEmbedTitleAreaContent = false;
	Overrides.bInitiallyMaximized = false;

	// An unset position falls back to the editor's saved window placement, which was saved for a different window size.
	Overrides.CenterRules = EAutoCenter::PreferredWorkArea;

	FDisplayMetrics DisplayMetrics;
	FDisplayMetrics::RebuildDisplayMetrics(DisplayMetrics);

	// The window size is in Slate units and the platform scales it by DPI, so a fixed size overflows scaled displays.
	const FPlatformRect& WorkArea = DisplayMetrics.PrimaryDisplayWorkAreaRect;
	const float DPIScale = FPlatformApplicationMisc::GetDPIScaleFactorAtPoint(static_cast<float>(WorkArea.Left), static_cast<float>(WorkArea.Top));
	const float WindowHeight = ((WorkArea.Bottom - WorkArea.Top) / DPIScale) * 0.7f;
	Overrides.WindowSize = FVector2D(WindowHeight * 1.4f, WindowHeight);

	return Overrides;
}

TSharedRef<SWidget> FModularTestHubMainFrame::CreateMainFrameContentWidget() const
{
	// Content lands after the frame exists; the runner tab needs the seeded root window to dock into.
	return SNullWidget::NullWidget;
}
