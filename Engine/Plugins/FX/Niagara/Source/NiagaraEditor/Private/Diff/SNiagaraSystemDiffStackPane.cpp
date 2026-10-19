// Copyright Epic Games, Inc. All Rights Reserved.

#include "Diff/SNiagaraSystemDiffStackPane.h"

#include "Customizations/NiagaraComponentDetails.h"
#include "IDetailsView.h"
#include "Modules/ModuleManager.h"
#include "NiagaraEditorModule.h"
#include "NiagaraSystem.h"
#include "PropertyEditorModule.h"
#include "Styling/AppStyle.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraSystemSelectionViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "NiagaraStackEditorData.h"
#include "ViewModels/Stack/NiagaraStackEntry.h"
#include "ViewModels/Stack/NiagaraStackItem.h"
#include "ViewModels/Stack/NiagaraStackViewModel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace SNiagaraSystemDiffStackPanePrivate
{
	// One tick for the selection stack to rebuild, one for the tree to regenerate its rows.
	constexpr int32 FramesToWaitAfterSelectionChange = 2;

	constexpr int32 StackViewIndex = 0;
	constexpr int32 UserParametersViewIndex = 1;
}

void SNiagaraSystemDiffStackPane::Construct(const FArguments& InArgs)
{
	check(InArgs._System);

	SystemViewModel = UE::Niagara::Diff::CreateDiffSystemViewModel(*InArgs._System);

	UNiagaraStackViewModel* SelectionStackViewModel = SystemViewModel->GetSelectionViewModel()->GetSelectionStackViewModel();
	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(4.0f)
		[
			SNew(STextBlock).Text(InArgs._Title).ToolTipText(InArgs._TitleToolTip).Font(FAppStyle::GetFontStyle("BoldFont"))
		]
		+ SVerticalBox::Slot().FillHeight(1.0f)
		[
			SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(2.0f)
			[
				SAssignNew(ContentSwitcher, SWidgetSwitcher)
				+ SWidgetSwitcher::Slot()
				[
					FNiagaraEditorModule::Get().GetWidgetProvider()->CreateStackView(*SelectionStackViewModel)
				]
				+ SWidgetSwitcher::Slot()
				[
					MakeUserParametersView(*InArgs._System)
				]
			]
		]
	];

	SelectAll();
}

SNiagaraSystemDiffStackPane::~SNiagaraSystemDiffStackPane()
{
	if (SystemViewModel.IsValid())
	{
		SystemViewModel->Cleanup();
	}
}

void SNiagaraSystemDiffStackPane::Focus(const FNiagaraDiffStackFocus& InFocus)
{
	using namespace SNiagaraSystemDiffStackPanePrivate;

	// User parameters live in their own panel in the system editor rather than in the stack.
	const bool bShowUserParameters = InFocus.Section == ENiagaraDiffStackSection::UserParameters;
	ContentSwitcher->SetActiveWidgetIndex(bShowUserParameters ? UserParametersViewIndex : StackViewIndex);

	HighlightedUserParameter = bShowUserParameters ? FName(InFocus.PropertyName) : NAME_None;
	if (bShowUserParameters)
	{
		PendingRow.Reset();
		return;
	}

	UNiagaraStackEntry* OwnerRoot = InFocus.IsEmpty() ? nullptr : UE::Niagara::Diff::FindFocusOwnerRoot(*SystemViewModel, InFocus);
	UNiagaraStackEntry* Row = OwnerRoot ? UE::Niagara::Diff::FindFocusRow(*OwnerRoot, InFocus) : nullptr;
	UE_LOGF(LogNiagaraEditor, Verbose, "Niagara diff focus %ls -> owner '%ls', row '%ls'", *InFocus.ToString(), OwnerRoot ? *OwnerRoot->GetDisplayName().ToString() : TEXT("<none>"), Row ? *Row->GetDisplayName().ToString() : TEXT("<none>"));

	if (InFocus.IsEmpty())
	{
		SelectAll();
		return;
	}

	// The emitter only exists on the other side of the diff, e.g. it was added or removed.
	if (OwnerRoot == nullptr)
	{
		SystemViewModel->GetSelectionViewModel()->EmptySelection();
		CurrentOwnerRoot.Reset();
		PendingRow.Reset();
		return;
	}

	PendingRowFrameDelay = 0;
	if (CurrentOwnerRoot.Get() != OwnerRoot)
	{
		SystemViewModel->GetSelectionViewModel()->UpdateSelectedEntries({ OwnerRoot }, {}, true);
		CurrentOwnerRoot = OwnerRoot;
		PendingRowFrameDelay = FramesToWaitAfterSelectionChange;
	}

	PendingRow = Row;
	if (Row == nullptr)
	{
		// Nothing to show on this side, e.g. the input was added or removed, so drop the previous change's highlight.
		FNiagaraStackEntrySelectionConfig Config;
		Config.bSelectRow = true;
		SystemViewModel->GetSelectionViewModel()->GetSelectionStackViewModel()->SelectStackEntry(nullptr, Config);
	}
	else if (!PendingRowTimer.IsValid())
	{
		PendingRowTimer = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SNiagaraSystemDiffStackPane::SelectPendingRow));
	}
}

EActiveTimerReturnType SNiagaraSystemDiffStackPane::SelectPendingRow(double InCurrentTime, float InDeltaTime)
{
	if (PendingRowFrameDelay > 0)
	{
		--PendingRowFrameDelay;
		return EActiveTimerReturnType::Continue;
	}

	UNiagaraStackEntry* Row = PendingRow.Get();
	if (Row != nullptr && Row->IsFinalized() == false)
	{
		if (RevealAdvancedAncestors(*Row))
		{
			// The owning items rebuild their filtered children on the next tick, after which the row is in the tree.
			PendingRowFrameDelay = 1;
			return EActiveTimerReturnType::Continue;
		}

		FNiagaraStackEntrySelectionConfig Config;
		Config.bScrollToAndExpand = true;
		Config.bSelectRow = true;
		Config.bPulse = true;
		SystemViewModel->GetSelectionViewModel()->GetSelectionStackViewModel()->SelectStackEntry(Row, Config);
	}
	PendingRow.Reset();
	PendingRowTimer.Reset();
	return EActiveTimerReturnType::Stop;
}

TSharedRef<SWidget> SNiagaraSystemDiffStackPane::MakeUserParametersView(UNiagaraSystem& System)
{
	// Same view as the system editor's User Parameters tab, without editing.
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::ENameAreaSettings::HideNameArea;
	DetailsViewArgs.bShowOptions = false;
	DetailsViewArgs.bShowPropertyMatrixButton = false;
	TSharedRef<IDetailsView> DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	DetailsView->RegisterInstancedCustomPropertyLayout(UNiagaraSystem::StaticClass(), FOnGetDetailCustomizationInstance::CreateSP(this, &SNiagaraSystemDiffStackPane::MakeUserParameterDetails));
	DetailsView->SetIsPropertyEditingEnabledDelegate(FIsPropertyEditingEnabled::CreateLambda([]() { return false; }));
	DetailsView->SetObject(&System);
	return DetailsView;
}

TSharedRef<IDetailCustomization> SNiagaraSystemDiffStackPane::MakeUserParameterDetails()
{
	return FNiagaraSystemUserParameterDetails::MakeInstanceWithHighlight(TAttribute<FName>::CreateSP(this, &SNiagaraSystemDiffStackPane::GetHighlightedUserParameter));
}

FName SNiagaraSystemDiffStackPane::GetHighlightedUserParameter() const
{
	return HighlightedUserParameter;
}

bool SNiagaraSystemDiffStackPane::RevealAdvancedAncestors(UNiagaraStackEntry& Row)
{
	bool bRevealedAny = false;
	for (UNiagaraStackEntry* Entry = &Row; Entry != nullptr; Entry = Entry->GetTypedOuter<UNiagaraStackEntry>())
	{
		const UNiagaraStackItemContent* Content = Cast<UNiagaraStackItemContent>(Entry);
		UNiagaraStackItem* OwningItem = Content && Content->GetIsAdvanced() ? Entry->GetTypedOuter<UNiagaraStackItem>() : nullptr;
		if (OwningItem != nullptr && OwningItem->GetStackEditorData().GetStackItemShowAdvanced(OwningItem->GetStackEditorDataKey(), false) == false)
		{
			// Only view state on the pane's private copy of the system.
			OwningItem->GetStackEditorData().SetStackItemShowAdvanced(OwningItem->GetStackEditorDataKey(), true);
			OwningItem->RefreshFilteredChildren();
			bRevealedAny = true;
		}
	}
	return bRevealedAny;
}

void SNiagaraSystemDiffStackPane::SelectAll()
{
	TArray<UNiagaraStackEntry*> Roots;
	Roots.Add(SystemViewModel->GetSystemStackViewModel()->GetRootEntry());
	for (const TSharedRef<FNiagaraEmitterHandleViewModel>& EmitterHandleViewModel : SystemViewModel->GetEmitterHandleViewModels())
	{
		Roots.Add(EmitterHandleViewModel->GetEmitterStackViewModel()->GetRootEntry());
	}
	SystemViewModel->GetSelectionViewModel()->UpdateSelectedEntries(Roots, {}, true);
	CurrentOwnerRoot.Reset();
	PendingRow.Reset();
}
