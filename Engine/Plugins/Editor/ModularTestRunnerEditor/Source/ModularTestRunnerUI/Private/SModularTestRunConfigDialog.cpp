// Copyright Epic Games, Inc. All Rights Reserved.

#include "SModularTestRunConfigDialog.h"

#if WITH_MODULAR_TEST_RUNNER

#include "InputCoreTypes.h"
#include "ModularTestRunnerUICore.h"
#include "ModularTestViewModel.h"
#include "TestItems.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ModularTestRunConfigDialog"

namespace
{
	constexpr int32 MaxNamedSkippedSuites = 5;
}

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
			.ToolTipText(this, &SModularTestRunConfigDialog::GetCheckedTestsSummaryToolTip)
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
		.ToolTipText(this, &SModularTestRunConfigDialog::GetBackendControlToolTip)
		.IsEnabled(this, &SModularTestRunConfigDialog::IsBackendControlEnabled)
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
			.ToolTipText(this, &SModularTestRunConfigDialog::GetRunCountControlToolTip)
			.MinValue(ModularTestRunnerUICore::MinRunCount)
			.MinSliderValue(ModularTestRunnerUICore::MinRunCount)
			.MaxValue(ModularTestRunnerUICore::MaxRunCount)
			.MaxSliderValue(ModularTestRunnerUICore::MaxRunCount)
			.IsEnabled(this, &SModularTestRunConfigDialog::IsRunCountControlEnabled)
			.Value(this, &SModularTestRunConfigDialog::GetRunCount)
			.OnValueChanged(this, &SModularTestRunConfigDialog::OnRunCountChanged)
			.OnValueCommitted(this, &SModularTestRunConfigDialog::OnRunCountCommitted)
		]
	];
}

SModularTestRunConfigDialog::FRunConfigCounts SModularTestRunConfigDialog::ComputeRunConfigCounts(TArray<FText>* OutSkippedSuiteLines) const
{
	const EMTFBackend SelectedBackend = ViewModel->GetBackend();

	FRunConfigCounts Counts;

	for (const TSharedPtr<FTestItemBase>& PluginItem : ViewModel->GetRootItems())
	{
		if (!PluginItem.IsValid())
		{
			continue;
		}

		for (const TSharedPtr<FTestItemBase>& SuiteItem : PluginItem->GetChildren())
		{
			if (!SuiteItem.IsValid() || SuiteItem->GetType() != FTestItemBase::Suite)
			{
				continue;
			}

			int32 SuiteCheckedTests = 0;

			for (const TSharedPtr<FTestItemBase>& TestItem : SuiteItem->GetChildren())
			{
				if (!TestItem.IsValid() || TestItem->GetType() != FTestItemBase::Test || !TestItem->IsChecked())
				{
					continue;
				}

				// Mirrors the toolbar count: a context-excluded or filter-hidden leaf reaches no run, so it is not part of this one.
				if (!TestItem->IsValid() || !ViewModel->IsItemVisible(TestItem))
				{
					continue;
				}

				++SuiteCheckedTests;
			}

			if (SuiteCheckedTests == 0)
			{
				continue;
			}

			const UE::MTF::E2E::FMTFBackendRequirement& Requirement = static_cast<const FSuiteItem&>(*SuiteItem).GetSuiteBackendRequirement();

			EMTFBackend RequiredBackend = SelectedBackend;
			const bool bSuiteSkips = Requirement.RequiresBackend(RequiredBackend) && RequiredBackend != SelectedBackend;

			Counts.Checked += SuiteCheckedTests;
			Counts.bAnyBackendConcept |= Requirement.Applicability != UE::MTF::E2E::EMTFBackendApplicability::NoConcept;

			if (!bSuiteSkips)
			{
				Counts.WillRun += SuiteCheckedTests;
				continue;
			}

			Counts.SkippedTests += SuiteCheckedTests;
			++Counts.SkippedSuites;

			// The cap bounds the formatting work, not just the output: past it the lines are never built.
			if (OutSkippedSuiteLines != nullptr && OutSkippedSuiteLines->Num() < MaxNamedSkippedSuites)
			{
				OutSkippedSuiteLines->Add(FText::FormatOrdered(LOCTEXT("SkippedSuiteLine", "{0} requires {1}"), FText::FromString(SuiteItem->GetDisplayName()), FText::FromString(LexToString(RequiredBackend))));
			}
		}
	}

	return Counts;
}

FText SModularTestRunConfigDialog::GetCheckedTestsSummary() const
{
	const FRunConfigCounts Counts = ComputeRunConfigCounts();

	FText SummaryText = FText::FormatOrdered(LOCTEXT("CheckedTestsSummary", "{0} {0}|plural(one=test,other=tests) checked"), Counts.Checked);

	if (Counts.SkippedTests > 0)
	{
		SummaryText = FText::FormatOrdered(LOCTEXT("CheckedTestsSummaryWithSkips", "{0} - {1} will run - {2} {2}|plural(one=suite,other=suites) ({3} {3}|plural(one=test,other=tests)) will skip"), SummaryText, Counts.WillRun, Counts.SkippedSuites, Counts.SkippedTests);
	}

	if (ViewModel->GetRunCount() == ModularTestRunnerUICore::MinRunCount)
	{
		return SummaryText;
	}

	// The multiplier belongs on the always-visible line; the control that sets it can be collapsed out of sight.
	return FText::FormatOrdered(LOCTEXT("CheckedTestsSummaryWithPasses", "{0}, {1} {1}|plural(one=pass,other=passes)"), SummaryText, ViewModel->GetRunCount());
}

FText SModularTestRunConfigDialog::GetCheckedTestsSummaryToolTip() const
{
	TArray<FText> SkippedSuiteLines;
	const FRunConfigCounts Counts = ComputeRunConfigCounts(&SkippedSuiteLines);

	if (Counts.SkippedSuites == 0)
	{
		return FText::GetEmpty();
	}

	if (Counts.SkippedSuites > SkippedSuiteLines.Num())
	{
		SkippedSuiteLines.Add(FText::FormatOrdered(LOCTEXT("SkippedSuitesOverflow", "and {0} more"), Counts.SkippedSuites - SkippedSuiteLines.Num()));
	}

	return FText::Join(FText::FromString(TEXT("\n")), SkippedSuiteLines);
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

TOptional<FText> SModularTestRunConfigDialog::GetTransientConfigDisabledReason() const
{
	if (ViewModel->IsRunning())
	{
		return LOCTEXT("ControlDisabledRunning", "A run is in flight.");
	}

	if (ViewModel->IsMountInFlight())
	{
		return LOCTEXT("ControlDisabledMounting", "A mount is refreshing the test list.");
	}

	if (ViewModel->IsDispatchBusy())
	{
		return LOCTEXT("ControlDisabledDispatch", "A test dispatch is in progress.");
	}

	return TOptional<FText>();
}

TOptional<FText> SModularTestRunConfigDialog::GetBackendControlDisabledReason() const
{
	// The transient reasons clear on their own and leave this control greyed anyway, so the one that waits on the user is named first.
	const FRunConfigCounts Counts = ComputeRunConfigCounts();
	if (Counts.Checked > 0 && !Counts.bAnyBackendConcept)
	{
		return LOCTEXT("BackendDisabledNoConcept", "No checked test declares a backend.");
	}

	return GetTransientConfigDisabledReason();
}

TOptional<FText> SModularTestRunConfigDialog::GetRunCountDisabledReason() const
{
	return GetTransientConfigDisabledReason();
}

bool SModularTestRunConfigDialog::IsBackendControlEnabled() const
{
	return !GetBackendControlDisabledReason().IsSet();
}

bool SModularTestRunConfigDialog::IsRunCountControlEnabled() const
{
	return !GetRunCountDisabledReason().IsSet();
}

FText SModularTestRunConfigDialog::GetBackendControlToolTip() const
{
	return GetBackendControlDisabledReason().Get(LOCTEXT("BackendToggleTooltip", "InProcess runs tests inside this editor. MultiProcess spawns worker editor processes; the first MultiProcess run is slower because the worker pool is not prewarmed."));
}

FText SModularTestRunConfigDialog::GetRunCountControlToolTip() const
{
	return GetRunCountDisabledReason().Get(LOCTEXT("RunCountTooltip", "Repeat the checked tests this many times in one run. Passes execute back to back in the same process; counts and timers accumulate and one summary is reported at the end."));
}

bool SModularTestRunConfigDialog::IsRunEnabled() const
{
	// Dispatch carries the whole checked set, so a selection this backend would skip end to end must not start either gate.
	if (ComputeRunConfigCounts().WillRun == 0)
	{
		return false;
	}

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
	const FRunConfigCounts Counts = ComputeRunConfigCounts();

	if (ViewModel->IsRunning())
	{
		return FText::FormatOrdered(LOCTEXT("QueueButton", "Queue {0} {0}|plural(one=test,other=tests)"), Counts.WillRun);
	}

	return FText::FormatOrdered(LOCTEXT("RunButton", "Run {0} {0}|plural(one=test,other=tests)"), Counts.WillRun);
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

	const FRunConfigCounts Counts = ComputeRunConfigCounts();

	if (Counts.Checked > 0 && Counts.WillRun == 0)
	{
		return LOCTEXT("RunButtonAllSkipToolTip", "Every checked test requires a different backend.");
	}

	// A live run only disables the queue gate when nothing is checked, so that reason must win while running.
	if (ViewModel->IsRunning() && Counts.Checked == 0)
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
