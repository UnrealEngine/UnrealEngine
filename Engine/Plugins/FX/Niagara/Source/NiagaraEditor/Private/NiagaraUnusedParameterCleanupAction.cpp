// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraUnusedParameterCleanupAction.h"

#if WITH_EDITORONLY_DATA

#include "Algo/AnyOf.h"
#include "AssetRegistry/AssetData.h"
#include "Dialog/SCustomDialog.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Misc/ScopedSlowTask.h"
#include "NiagaraEditorCommon.h"
#include "NiagaraSystem.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SNiagaraUnusedParameterPicker.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NiagaraUnusedParameterCleanup"

namespace NiagaraUnusedParameterCleanupActionPrivate
{
	/** Deleting a parameter can leave the thing that fed it dead in turn. */
	constexpr int32 MaxRemovalPasses = 5;

	struct FScopeChoice
	{
		ENiagaraParameterCleanupScope Scope = ENiagaraParameterCleanupScope::All;
		bool bShowParametersFirst = true;
		bool bShowReport = true;
	};

	void ShowNotification(const FText& Message, bool bSuccess)
	{
		FNotificationInfo Info(Message);
		Info.ExpireDuration = 6.0f;
		Info.bUseSuccessFailIcons = true;

		TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info);
		if (Notification.IsValid())
		{
			Notification->SetCompletionState(bSuccess ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
		}
	}

	/** @return False when the user cancelled. */
	bool PromptForScope(FScopeChoice& OutChoice)
	{
		TSharedRef<TMap<ENiagaraParameterCleanupScope, bool>> Selected = MakeShared<TMap<ENiagaraParameterCleanupScope, bool>>();
		Selected->Add(ENiagaraParameterCleanupScope::UserParameters, true);
		Selected->Add(ENiagaraParameterCleanupScope::SystemParameters, true);
		Selected->Add(ENiagaraParameterCleanupScope::EmitterParameters, false);
		Selected->Add(ENiagaraParameterCleanupScope::ParticleParameters, false);

		TSharedRef<bool> bShowParametersFirst = MakeShared<bool>(true);
		TSharedRef<bool> bShowReport = MakeShared<bool>(true);

		TSharedRef<SVerticalBox> Content = SNew(SVerticalBox);
		Content->AddSlot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("ScopePrompt", "Review parameters in these namespaces. A parameter is offered only when nothing reads or binds it."))
			.AutoWrapText(true)
		];

		auto AddScopeCheckBox = [&Content, Selected](ENiagaraParameterCleanupScope Scope, const FText& Label, const FText& ToolTip)
		{
			Content->AddSlot().AutoHeight().Padding(0.0f, 2.0f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([Selected, Scope]() { return Selected->FindRef(Scope) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([Selected, Scope](ECheckBoxState NewState) { Selected->Add(Scope, NewState == ECheckBoxState::Checked); })
				.ToolTipText(ToolTip)
				[
					SNew(STextBlock).Text(Label)
				]
			];
		};

		AddScopeCheckBox(
			ENiagaraParameterCleanupScope::UserParameters,
			LOCTEXT("ScopeUser", "User"),
			LOCTEXT("ScopeUserToolTip", "Exposed User parameters. A Blueprint or C++ caller that drives one by name cannot be seen by this scan."));
		AddScopeCheckBox(
			ENiagaraParameterCleanupScope::SystemParameters,
			LOCTEXT("ScopeSystem", "System"),
			LOCTEXT("ScopeSystemToolTip", "Custom System parameters. Built-in System parameters are always kept."));
		AddScopeCheckBox(
			ENiagaraParameterCleanupScope::EmitterParameters,
			LOCTEXT("ScopeEmitter", "Emitter"),
			LOCTEXT("ScopeEmitterToolTip", "Emitter parameters written by this asset's own Set Parameters modules."));
		AddScopeCheckBox(
			ENiagaraParameterCleanupScope::ParticleParameters,
			LOCTEXT("ScopeParticle", "Particle"),
			LOCTEXT("ScopeParticleToolTip", "Particle attributes written by this asset's own Set Parameters modules. A consumer outside the asset, such as a sim cache, cannot be seen by this scan."));

		Content->AddSlot().AutoHeight().Padding(0.0f, 12.0f, 0.0f, 0.0f)
		[
			SNew(SCheckBox)
			.IsChecked_Lambda([bShowParametersFirst]() { return *bShowParametersFirst ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([bShowParametersFirst](ECheckBoxState NewState) { *bShowParametersFirst = NewState == ECheckBoxState::Checked; })
			.ToolTipText(LOCTEXT("ShowParametersFirstToolTip", "Review the parameters and choose which to remove. Unticked, everything found is removed without asking."))
			[
				SNew(STextBlock).Text(LOCTEXT("ShowParametersFirst", "Show parameters before removing"))
			]
		];

		Content->AddSlot().AutoHeight().Padding(0.0f, 2.0f, 0.0f, 0.0f)
		[
			SNew(SCheckBox)
			.IsChecked_Lambda([bShowReport]() { return *bShowReport ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([bShowReport](ECheckBoxState NewState) { *bShowReport = NewState == ECheckBoxState::Checked; })
			[
				SNew(STextBlock).Text(LOCTEXT("ShowReport", "Show a report when finished"))
			]
		];

		TSharedRef<SCustomDialog> Dialog = SNew(SCustomDialog)
			.Title(LOCTEXT("ScopeTitle", "Cleanup Unused Parameters"))
			.Buttons({
				SCustomDialog::FButton(LOCTEXT("ContinueButton", "Continue"))
					.SetPrimary(true)
					.SetButtonRole(SCustomDialog::EButtonRole::Confirm)
					.SetIsEnabled(TAttribute<bool>::CreateLambda([Selected]() { return Algo::AnyOf(*Selected, [](const TPair<ENiagaraParameterCleanupScope, bool>& Pair) { return Pair.Value; }); }))
					.SetToolTipText(LOCTEXT("ContinueButtonToolTip", "Select at least one namespace to review.")),
				SCustomDialog::FButton(LOCTEXT("CancelButton", "Cancel")).SetButtonRole(SCustomDialog::EButtonRole::Cancel)
			})
			.Content()
			[
				Content
			];

		if (Dialog->ShowModal() != 0)
		{
			return false;
		}

		OutChoice.Scope = ENiagaraParameterCleanupScope::None;
		for (const TPair<ENiagaraParameterCleanupScope, bool>& Pair : *Selected)
		{
			if (Pair.Value)
			{
				OutChoice.Scope |= Pair.Key;
			}
		}
		OutChoice.bShowParametersFirst = *bShowParametersFirst;
		OutChoice.bShowReport = *bShowReport;

		return true;
	}

	/** @return The parameters the user kept checked, empty when they cancelled. */
	TArray<FNiagaraUnusedParameterSelection> PromptForParameters(TConstArrayView<FNiagaraUnusedParameterSelection> Candidates, bool bShowSystemNames, bool bIsAdditionalPass)
	{
		int32 TotalParameters = 0;
		for (const FNiagaraUnusedParameterSelection& Candidate : Candidates)
		{
			TotalParameters += Candidate.Usages.Num();
		}

		const FText Summary = FText::Format(
			bIsAdditionalPass
				? LOCTEXT("PickerAdditionalSummary", "Removing those parameters left {1} more with nothing reading or binding them, across {0} asset(s). Cancelling does not undo the earlier passes.")
				: LOCTEXT("PickerSummary", "Nothing reads or binds these {1} parameter(s), across {0} asset(s). Untick anything you want to keep.\n\nEdited assets are left unsaved for review."),
			Candidates.Num(),
			TotalParameters);

		TSharedPtr<SNiagaraUnusedParameterPicker> Picker;
		TSharedRef<SCustomDialog> Dialog = SNew(SCustomDialog)
			.Title(bIsAdditionalPass ? LOCTEXT("PickerAdditionalTitle", "Confirm Additional Removal") : LOCTEXT("PickerTitle", "Remove Unused Parameters"))
			.UseScrollBox(false)
			.Buttons({
				SCustomDialog::FButton(LOCTEXT("RemoveButton", "Remove Checked")).SetPrimary(true).SetButtonRole(SCustomDialog::EButtonRole::Confirm),
				SCustomDialog::FButton(LOCTEXT("CancelButton", "Cancel")).SetButtonRole(SCustomDialog::EButtonRole::Cancel)
			})
			.Content()
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 8.0f)
				[
					SNew(STextBlock).Text(Summary).AutoWrapText(true)
				]
				+ SVerticalBox::Slot().FillHeight(1.0f)
				[
					// Bounded or the tree grows to fit every row instead of scrolling.
					SNew(SBox)
					.MinDesiredWidth(560.0f)
					.MinDesiredHeight(320.0f)
					.MaxDesiredHeight(520.0f)
					[
						SAssignNew(Picker, SNiagaraUnusedParameterPicker)
						.Candidates(TArray<FNiagaraUnusedParameterSelection>(Candidates))
						.ShowSystemNames(bShowSystemNames)
					]
				]
			];

		if (Dialog->ShowModal() != 0)
		{
			return TArray<FNiagaraUnusedParameterSelection>();
		}

		return Picker->GetCheckedParameters();
	}

	/** Read-only but selectable, so the report can be copied out. */
	void ShowReport(const FString& ReportText)
	{
		TSharedRef<SCustomDialog> Dialog = SNew(SCustomDialog)
			.Title(LOCTEXT("ReportTitle", "Unused Parameter Cleanup Report"))
			.UseScrollBox(false)
			.Buttons({ SCustomDialog::FButton(LOCTEXT("CloseButton", "Close")).SetPrimary(true).SetButtonRole(SCustomDialog::EButtonRole::Confirm) })
			.Content()
			[
				SNew(SBox).MinDesiredWidth(620.0f).MinDesiredHeight(360.0f)
				[
					SNew(SMultiLineEditableTextBox)
					.Text(FText::FromString(ReportText))
					.IsReadOnly(true)
					.AllowContextMenu(true)
					.AutoWrapText(false)
				]
			];

		Dialog->ShowModal();
	}

	/** @return False when a scan could not complete, in which case nothing may be removed. */
	bool BuildCandidates(TConstArrayView<TStrongObjectPtr<UNiagaraSystem>> Systems, ENiagaraParameterCleanupScope Scope, TArray<FNiagaraUnusedParameterSelection>& OutCandidates, FText& OutError)
	{
		// Analysis rebuilds a parameter map history per output node, so a folder's worth of systems
		// is slow enough to need feedback.
		FScopedSlowTask SlowTask(Systems.Num(), LOCTEXT("AnalysingSystems", "Analysing Niagara systems..."));
		SlowTask.MakeDialogDelayed(0.5f);

		for (const TStrongObjectPtr<UNiagaraSystem>& System : Systems)
		{
			SlowTask.EnterProgressFrame();

			const FNiagaraUnusedParameterAnalysis Analysis = FNiagaraUnusedParameterCleanup::Analyze(*System, Scope);
			if (Analysis.Error.IsSet())
			{
				OutError = FText::Format(LOCTEXT("AnalysisIncomplete", "Could not analyse '{0}': {1}"), FText::FromString(System->GetPathName()), Analysis.Error.GetValue());
				return false;
			}

			FNiagaraUnusedParameterSelection Candidate;
			Candidate.System = System.Get();
			for (const FNiagaraParameterUsage& Usage : Analysis.Usages)
			{
				if (Usage.Verdict == ENiagaraParameterUsageVerdict::Unused)
				{
					Candidate.Usages.Add(Usage);
				}
			}

			if (Candidate.Usages.IsEmpty() == false)
			{
				OutCandidates.Add(MoveTemp(Candidate));
			}
		}

		return true;
	}

	struct FCleanupResult
	{
		int32 RemovedCount = 0;
		TOptional<FText> Error;
	};

	/** Reports the outcome rather than notifying, so a later failure cannot contradict earlier progress. */
	FCleanupResult RunCleanup(TConstArrayView<TStrongObjectPtr<UNiagaraSystem>> Systems, ENiagaraParameterCleanupScope Scope, bool bShowSystemNames, bool bShowParametersFirst, FString& OutReport)
	{
		FCleanupResult Result;

		for (int32 Pass = 0; Pass < MaxRemovalPasses; ++Pass)
		{
			TArray<FNiagaraUnusedParameterSelection> Candidates;
			FText Error;
			if (BuildCandidates(Systems, Scope, Candidates, Error) == false)
			{
				UE_LOGF(LogNiagaraEditor, Error, "Niagara unused parameter cleanup stopped: %ls", *Error.ToString());
				Result.Error = Error;
				return Result;
			}

			if (Candidates.IsEmpty())
			{
				break;
			}

			const TArray<FNiagaraUnusedParameterSelection> Chosen = bShowParametersFirst
				? PromptForParameters(Candidates, bShowSystemNames, Pass > 0)
				: Candidates;

			if (Chosen.IsEmpty())
			{
				break;
			}

			int32 RemovedThisPass = 0;
			for (const FNiagaraUnusedParameterSelection& Selection : Chosen)
			{
				UNiagaraSystem* System = Selection.System.Get();
				if (System == nullptr)
				{
					continue;
				}

				const TArray<FNiagaraParameterUsage> Removed = FNiagaraUnusedParameterCleanup::Remove(*System, Selection.Usages);
				RemovedThisPass += Removed.Num();

				if (Removed.IsEmpty() == false)
				{
					System->MarkPackageDirty();

					OutReport += System->GetPathName();
					OutReport += LINE_TERMINATOR;
					for (const FNiagaraParameterUsage& Usage : Removed)
					{
						const FString ParameterName = Usage.OwningEmitterName.IsNone()
							? Usage.Parameter.GetName().ToString()
							: FString::Printf(TEXT("%s (%s)"), *Usage.Parameter.GetName().ToString(), *Usage.OwningEmitterName.ToString());

						OutReport += TEXT("    ");
						OutReport += ParameterName;
						OutReport += LINE_TERMINATOR;

						UE_LOGF(LogNiagaraEditor, Log, "Removed unused Niagara parameter '%ls' from '%ls'", *ParameterName, *System->GetPathName());
					}
					OutReport += LINE_TERMINATOR;
				}

				if (Removed.Num() != Selection.Usages.Num())
				{
					UE_LOGF(LogNiagaraEditor, Warning, "Removed %d of %d requested parameters from '%ls'; the rest could not be verified absent", Removed.Num(), Selection.Usages.Num(), *System->GetPathName());
				}
			}

			Result.RemovedCount += RemovedThisPass;

			// Without progress another pass would re-offer the same parameters and ask again forever.
			if (RemovedThisPass == 0)
			{
				break;
			}
		}

		return Result;
	}

	void FinishCleanup(const FCleanupResult& Result, bool bShowReport, const FString& Report)
	{
		if (Result.Error.IsSet())
		{
			// Reports what was already removed, because stopping does not undo the earlier passes.
			const FText Message = Result.RemovedCount == 0
				? FText::Format(LOCTEXT("CleanupStopped", "{0}\n\nNothing has been removed."), Result.Error.GetValue())
				: FText::Format(LOCTEXT("CleanupStoppedPartial", "{0}\n\nStopped after removing {1} parameter(s). Review and save the edited assets."), Result.Error.GetValue(), Result.RemovedCount);

			ShowNotification(Message, false);
		}
		else if (Result.RemovedCount == 0)
		{
			ShowNotification(LOCTEXT("NothingRemoved", "No unused Niagara parameters were removed."), true);
		}
		else
		{
			ShowNotification(FText::Format(LOCTEXT("RemovedSummary", "Removed {0} unused Niagara parameter(s). Review and save the edited assets."), Result.RemovedCount), true);
		}

		// Shown after a failure too: it is the only record of which assets were modified.
		if (bShowReport && Result.RemovedCount > 0)
		{
			ShowReport(Report);
		}
	}
}

void NiagaraUnusedParameterCleanupAction::ExecuteForAssets(TConstArrayView<FAssetData> SelectedAssets)
{
	using namespace NiagaraUnusedParameterCleanupActionPrivate;

	FScopeChoice Choice;
	if (PromptForScope(Choice) == false)
	{
		return;
	}

	// Rooted for the whole operation: GetAsset() does not keep an otherwise unreferenced asset
	// alive, and the systems have to survive every prompt and removal pass.
	TArray<TStrongObjectPtr<UNiagaraSystem>> Systems;
	for (const FAssetData& SelectedAsset : SelectedAssets)
	{
		if (UNiagaraSystem* System = Cast<UNiagaraSystem>(SelectedAsset.GetAsset()))
		{
			Systems.AddUnique(TStrongObjectPtr<UNiagaraSystem>(System));
		}
	}

	if (Systems.IsEmpty())
	{
		ShowNotification(LOCTEXT("NoSystems", "No Niagara Systems were selected."), false);
		return;
	}

	FString Report;
	const FCleanupResult Result = RunCleanup(Systems, Choice.Scope, true, Choice.bShowParametersFirst, Report);
	FinishCleanup(Result, Choice.bShowReport, Report);
}

void NiagaraUnusedParameterCleanupAction::ExecuteForSystem(UNiagaraSystem& System)
{
	using namespace NiagaraUnusedParameterCleanupActionPrivate;

	TArray<TStrongObjectPtr<UNiagaraSystem>> Systems;
	Systems.Emplace(&System);

	FString Report;
	const FCleanupResult Result = RunCleanup(Systems, ENiagaraParameterCleanupScope::All, false, true, Report);
	FinishCleanup(Result, false, Report);
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITORONLY_DATA
