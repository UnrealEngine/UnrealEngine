// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubmitToolWindow.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Widgets/AutoUpdateWidget.h"
#include "Widgets/SubmitToolWidget.h"
#include "Widgets/SWindow.h"
#include "Lore/LoreChangelistService.h"
#include "Models/ModelInterface.h"
#include "Models/SubmitToolUserPrefs.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SButton.h"
#include "Framework/Application/SlateApplication.h"

SubmitToolWindow::SubmitToolWindow(FModelInterface* modelInterface) : ModelInterface(modelInterface)
{}

TSharedRef<SDockTab> SubmitToolWindow::BuildMainTab(TSharedPtr<SWindow> InParentWindow, TSharedPtr<FSubmitToolOutputLogHistory> InLogHistory)
{
	//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
	// Create a submit files window
	MainTab = SNew(SDockTab)
		.TabRole(ETabRole::MajorTab)
		.OnCanCloseTab(SDockTab::FCanCloseTab::CreateRaw(this, &SubmitToolWindow::OnCanCloseTab))
		.OnTabClosed_Lambda([](TSharedRef<SDockTab> Tab){
							const TSharedPtr<SWindow> Window = Tab->GetParentWindow();
							FSubmitToolUserPrefs* Prefs = FSubmitToolUserPrefs::Get();
							if (!Window.IsValid() || Prefs == nullptr)
							{
								return;
							}

							Prefs->bWindowMaximized = Window->IsWindowMaximized();
							// Only Windows reports the restored placement; Mac and Linux return the current bounds.
							const bool bHasRestoredPlacement = PLATFORM_WINDOWS && (Prefs->bWindowMaximized || Window->IsWindowMinimized());
							if (bHasRestoredPlacement)
							{
								// Save the restored placement, not the maximized or minimized one.
								FSlateRect RestoredRect = Window->GetNonMaximizedRectInScreen();
								Prefs->WindowPosition = FVector2D(RestoredRect.Left, RestoredRect.Top);
								if (!Window->HasOSWindowBorder())
								{
									// WindowSize is a client size: strip the border and title bar Slate draws.
									// Use the scale at the restored position, as Resize() does on the next launch.
									const float DPIScale = FPlatformApplicationMisc::GetDPIScaleFactorAtPoint(RestoredRect.Left, RestoredRect.Top);
									const FOptionalSize TitleBarSize = Window->GetTitleBarSize();
									RestoredRect = RestoredRect.InsetBy(Window->GetNonMaximizedWindowBorderSize() * DPIScale)
										.InsetBy(FMargin(0.0f, (TitleBarSize.IsSet() ? TitleBarSize.Get() : 0.0f) * DPIScale, 0.0f, 0.0f));
								}
								Prefs->WindowSize = FVector2D(RestoredRect.GetSize());
							}
							else if (!Prefs->bWindowMaximized)
							{
								// A maximized window without a restored placement keeps the last saved one.
								Prefs->WindowPosition = FVector2D(Window->GetPositionInScreen());
								Prefs->WindowSize = FVector2D(Window->GetClientSizeInScreen());
							}
						})
		.Label_Lambda([&ModelInterface = ModelInterface]()
		{
			return FText::Format(
				NSLOCTEXT("SubmitTool", "TabLabel", "{0}: {1}"),
				ModelInterface->GetUserFacingIdLabel(),
				FText::FromString(ModelInterface->GetUserFacingId()));
		});

	if (ModelInterface->CheckForNewVersion())
	{
		CreateAutoUpdateSubmitToolContent(InParentWindow, InLogHistory);

		// Retrying straight away would replace the failure the pane is reporting with a download that
		// is about to hit the same problem, so leave the retry to the Download button this once.
		if (FSubmitToolUserPrefs::Get()->bAutoUpdate && ModelInterface->GetPreviousUpdateError().IsEmpty())
		{
			ModelInterface->InstallLatestVersion();
		}
	}
	else
	{
		CreateMainSubmitToolContent(InParentWindow, InLogHistory);
	}

	return MainTab.ToSharedRef();
}

void SubmitToolWindow::CreateAutoUpdateSubmitToolContent(TSharedPtr<SWindow> InParentWindow, TSharedPtr<FSubmitToolOutputLogHistory> InLogHistory)
{
	TSharedRef<SAutoUpdateWidget> AutoUpdateWidget =
		SNew(SAutoUpdateWidget)
		.ModelInterface(ModelInterface)
		.OnAutoUpdateCancelled_Lambda([InParentWindow, this, InLogHistory]() mutable { CreateMainSubmitToolContent(InParentWindow, MoveTemp(InLogHistory)); });

	ModelInterface->SetMainTab(MainTab);
	MainTab->SetContent(AutoUpdateWidget);
}

void SubmitToolWindow::CreateMainSubmitToolContent(TSharedPtr<SWindow> InParentWindow, TSharedPtr<FSubmitToolOutputLogHistory> InLogHistory)
{
	TSharedRef<SubmitToolWidget> SourceControlWidget =
		SNew(SubmitToolWidget, InLogHistory)
		.ParentWindow(InParentWindow)
		.ParentTab(MainTab)
		.ModelInterface(ModelInterface);

	ModelInterface->SetMainTab(MainTab);
	MainTab->SetContent(SourceControlWidget);
}

bool SubmitToolWindow::OnCanCloseTab()
{
	if (ModelInterface->IsBlockingOperationRunning() || ModelInterface->IsP4OperationRunning())
	{
		TSharedPtr<SWindow> WaitForP4Dialog = SNew(SWindow)
			.Title(FText::FromString("Closing requested"))
			.SizingRule(ESizingRule::Autosized)
			.SupportsMaximize(false)
			.SupportsMinimize(false)
			.HasCloseButton(false);

		WaitForP4Dialog->SetContent(
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.Padding(5)
			.VAlign(VAlign_Fill)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text_Lambda([this]()
					{
						return FText::FromString(ModelInterface->IsLoreMode()
							? FLoreChangelistService::GetCloseWaitText(ModelInterface->IsLoreSubmitInFlight())
							: FString(TEXT("The window will close automatically once the current p4 operation is finished.")));
					})
				]
				+SVerticalBox::Slot()
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.Text(FText::FromString(TEXT("Cancel Operations")))
					// A Lore commit and push cannot be cancelled, and stopping it halfway is what to avoid.
					.IsEnabled_Lambda([this]() { return !ModelInterface->IsLoreSubmitInFlight(); })
					.OnClicked_Lambda([this]() { ModelInterface->CancelP4Operations(); return FReply::Handled(); })
				]
			]
		);

		FSlateApplication::Get().AddModalWindow(WaitForP4Dialog.ToSharedRef(), nullptr, true);
		WaitForP4Dialog->ShowWindow();

		FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateLambda([WaitForP4Dialog, this](float InDeltaTime)
			{
				if (ModelInterface->IsBlockingOperationRunning() || ModelInterface->IsP4OperationRunning())
				{
					return true;
				}

				WaitForP4Dialog->RequestDestroyWindow();
				MainTab->RequestCloseTab();

				return false;
			})
		);

		return false;
	}

	return true;
}

