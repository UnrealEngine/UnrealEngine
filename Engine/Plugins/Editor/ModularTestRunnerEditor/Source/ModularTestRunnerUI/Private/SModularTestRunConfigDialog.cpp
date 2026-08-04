// Copyright Epic Games, Inc. All Rights Reserved.

#include "SModularTestRunConfigDialog.h"

#if WITH_MODULAR_TEST_RUNNER

#include "InputCoreTypes.h"
#include "ModularTestRunnerUICore.h"
#include "ModularTestViewModel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ModularTestRunConfigDialog"

void SModularTestRunConfigDialog::Construct(const FArguments& InArgs)
{
	ViewModel = InArgs._ViewModel;
	OnRunRequested = InArgs._OnRunRequested;
	OnCancelRequested = InArgs._OnCancelRequested;

	check(ViewModel.IsValid());

	ChildSlot
	.Padding(8.f)
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 8.f)
		[
			SNew(STextBlock)
			.Text(this, &SModularTestRunConfigDialog::GetCheckedTestsSummary)
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 0.f, 0.f, 4.f)
		[
			BuildBackendControl()
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 4.f, 0.f, 8.f)
		[
			SNew(SExpandableArea)
			// A hydrated multiplier is invisible behind a collapsed header, so a non-default run count opens the section that owns it.
			.InitiallyCollapsed(ViewModel->GetRunCount() == ModularTestRunnerUICore::MinRunCount)
			.HeaderContent()
			[
				SNew(STextBlock)
				.Text(LOCTEXT("AdvancedHeader", "Advanced"))
			]
			.BodyContent()
			[
				BuildRunCountControl()
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				SNew(SSpacer)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.f, 0.f, 4.f, 0.f)
			[
				SAssignNew(RunButton, SButton)
				.Text(this, &SModularTestRunConfigDialog::GetRunButtonText)
				.ToolTipText(this, &SModularTestRunConfigDialog::GetRunButtonToolTip)
				.IsEnabled(this, &SModularTestRunConfigDialog::IsRunEnabled)
				.OnClicked(this, &SModularTestRunConfigDialog::OnClickRun)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("CancelButton", "Cancel"))
				.ToolTipText(LOCTEXT("CancelButtonTooltip", "Close without starting a run"))
				.OnClicked(this, &SModularTestRunConfigDialog::OnClickCancel)
			]
		]
	];
}

TSharedRef<SWidget> SModularTestRunConfigDialog::BuildBackendControl()
{
	return SNew(SHorizontalBox)

	+ SHorizontalBox::Slot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	.Padding(0.f, 0.f, 8.f, 0.f)
	[
		SNew(STextBlock)
		.Text(LOCTEXT("BackendLabel", "Backend:"))
	]

	+ SHorizontalBox::Slot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	[
		SNew(SSegmentedControl<EMTFBackend>)
		.ToolTipText(LOCTEXT("BackendToggleTooltip", "InProcess runs tests inside this editor. MultiProcess spawns worker editor processes; the first MultiProcess run is slower because the worker pool is not prewarmed."))
		.IsEnabled(this, &SModularTestRunConfigDialog::IsConfigEditable)
		.Value(this, &SModularTestRunConfigDialog::GetBackend)
		.OnValueChanged(this, &SModularTestRunConfigDialog::OnBackendChanged)

		+ SSegmentedControl<EMTFBackend>::Slot(EMTFBackend::InProcess)
		.Text(LOCTEXT("BackendInProcess", "InProcess"))

		+ SSegmentedControl<EMTFBackend>::Slot(EMTFBackend::MultiProcess)
		.Text(LOCTEXT("BackendMultiProcess", "MultiProcess"))
	];
}

TSharedRef<SWidget> SModularTestRunConfigDialog::BuildRunCountControl()
{
	return SNew(SHorizontalBox)

	+ SHorizontalBox::Slot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	.Padding(0.f, 0.f, 8.f, 0.f)
	[
		SNew(STextBlock)
		.Text(LOCTEXT("RunCountLabel", "Run count:"))
	]

	+ SHorizontalBox::Slot()
	.AutoWidth()
	.VAlign(VAlign_Center)
	[
		SNew(SBox)
		.WidthOverride(80.f)
		[
			SNew(SSpinBox<int32>)
			.ToolTipText(LOCTEXT("RunCountTooltip", "Repeat the checked tests this many times in one run. Passes execute back to back in the same process; counts and timers accumulate and one summary is reported at the end."))
			.MinValue(ModularTestRunnerUICore::MinRunCount)
			.MinSliderValue(ModularTestRunnerUICore::MinRunCount)
			.MaxValue(ModularTestRunnerUICore::MaxRunCount)
			.MaxSliderValue(ModularTestRunnerUICore::MaxRunCount)
			.IsEnabled(this, &SModularTestRunConfigDialog::IsConfigEditable)
			.Value(this, &SModularTestRunConfigDialog::GetRunCount)
			.OnValueChanged(this, &SModularTestRunConfigDialog::OnRunCountChanged)
			.OnValueCommitted(this, &SModularTestRunConfigDialog::OnRunCountCommitted)
		]
	];
}

FText SModularTestRunConfigDialog::GetCheckedTestsSummary() const
{
	const FText CheckedText = FText::FormatOrdered(LOCTEXT("CheckedTestsSummary", "{0} {0}|plural(one=test,other=tests) checked"), ViewModel->GetCheckedTestItemsCount());

	if (ViewModel->GetRunCount() == ModularTestRunnerUICore::MinRunCount)
	{
		return CheckedText;
	}

	// The multiplier belongs on the always-visible line; the control that sets it can be collapsed out of sight.
	return FText::FormatOrdered(LOCTEXT("CheckedTestsSummaryWithPasses", "{0}, {1} {1}|plural(one=pass,other=passes)"), CheckedText, ViewModel->GetRunCount());
}

EMTFBackend SModularTestRunConfigDialog::GetBackend() const
{
	return ViewModel->GetBackend();
}

void SModularTestRunConfigDialog::OnBackendChanged(EMTFBackend NewBackend)
{
	// The flip rebuilds and re-checks the run-by-default set, so the selection is handed over rather than reapplied here: the rebuild can land async.
	ViewModel->SetPendingCheckedTestKeys(ModularTestRunnerUICore::CaptureCheckedTestKeys(ViewModel->GetRootItems()));

	ViewModel->SetBackend(NewBackend);
}

int32 SModularTestRunConfigDialog::GetRunCount() const
{
	return ViewModel->GetRunCount();
}

void SModularTestRunConfigDialog::OnRunCountChanged(int32 NewRunCount)
{
	ViewModel->SetRunCount(NewRunCount);
}

// Committing rather than every drag step is what keeps a slider sweep from writing the config once per pixel.
void SModularTestRunConfigDialog::OnRunCountCommitted(int32 NewRunCount, ETextCommit::Type)
{
	ViewModel->SetRunCount(NewRunCount);
	ViewModel->PersistRunCount();
}

bool SModularTestRunConfigDialog::IsConfigEditable() const
{
	return !ViewModel->IsRunning() && !ViewModel->IsDispatchBusy() && !ViewModel->IsMountInFlight();
}

bool SModularTestRunConfigDialog::IsRunEnabled() const
{
	// A live run routes the accept to the queue gate instead of the dispatch gate.
	if (ViewModel->IsRunning())
	{
		return ViewModel->CanQueueRun();
	}

	// IsMountInFlight is discovery, which IsDispatchBusy already covers, so testing it again would only restate the guard.
	return ViewModel->CanRun() && !ViewModel->IsDispatchBusy();
}

FText SModularTestRunConfigDialog::GetRunButtonText() const
{
	return ViewModel->IsRunning() ? LOCTEXT("QueueButton", "Queue") : LOCTEXT("RunButton", "Run");
}

FText SModularTestRunConfigDialog::GetRunButtonToolTip() const
{
	if (IsRunEnabled())
	{
		if (ViewModel->IsRunning())
		{
			return LOCTEXT("QueueButtonToolTip", "Queue the checked tests to run after the current run finishes");
		}

		return LOCTEXT("RunButtonToolTip", "Start the checked tests with this configuration");
	}

	// A live run only disables the queue gate when nothing is checked, so that reason must win while running.
	if (ViewModel->IsRunning() && ViewModel->GetCheckedTestItemsCount() == 0)
	{
		return LOCTEXT("RunButtonNothingCheckedToolTip", "Check at least one test in the runner window first.");
	}

	if (ViewModel->IsMountInFlight())
	{
		return LOCTEXT("RunButtonMountingToolTip", "Test plugins are still mounting. This finishes on its own.");
	}

	if (ViewModel->IsDispatchBusy())
	{
		return LOCTEXT("RunButtonBusyToolTip", "Another test run is in progress. Wait for it to finish.");
	}

	return LOCTEXT("RunButtonNothingCheckedToolTip", "Check at least one test in the runner window first.");
}

TSharedPtr<SWidget> SModularTestRunConfigDialog::GetInitialFocusWidget() const
{
	return RunButton;
}

FReply SModularTestRunConfigDialog::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::Escape)
	{
		return OnClickCancel();
	}

	if (InKeyEvent.GetKey() == EKeys::Enter && IsRunEnabled())
	{
		return OnClickRun();
	}

	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

FReply SModularTestRunConfigDialog::OnClickRun()
{
	ViewModel->PersistRunCount();

	OnRunRequested.ExecuteIfBound();

	return FReply::Handled();
}

FReply SModularTestRunConfigDialog::OnClickCancel()
{
	OnCancelRequested.ExecuteIfBound();

	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_MODULAR_TEST_RUNNER
