// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diff/SNiagaraSystemDiffStackPane.h"

#include "Customizations/NiagaraComponentDetails.h"
#include "DetailTreeNode.h"
#include "Diff/NiagaraDiffTypes.h"
#include "EditorViewportClient.h"
#include "IDetailTreeNode.h"
#include "IDetailsView.h"
#include "Modules/ModuleManager.h"
#include "NiagaraComponent.h"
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
#include "UObject/Package.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SNiagaraSimCacheViewport.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace SNiagaraSystemDiffStackPanePrivate
{
	// One tick for the selection stack to rebuild, one for the tree to regenerate its rows.
	constexpr int32 FramesToWaitAfterSelectionChange = 2;

	constexpr int32 StackViewIndex = 0;
	constexpr int32 UserParametersViewIndex = 1;

	// Parents of a changed row get its colour at this strength, so collapsed items still show they contain changes.
	constexpr float ParentMarkerOpacity = 0.4f;

	constexpr float PreviewCameraDistance = 600.0f;

	TOptional<FLinearColor> GetKindColor(ENiagaraDiffKind Kind, bool bIsOldSide)
	{
		switch (Kind)
		{
			case ENiagaraDiffKind::Added:	return bIsOldSide ? TOptional<FLinearColor>() : FLinearColor(0.15f, 0.75f, 0.25f);
			case ENiagaraDiffKind::Removed:	return bIsOldSide ? FLinearColor(0.9f, 0.2f, 0.2f) : TOptional<FLinearColor>();
			case ENiagaraDiffKind::Changed:	return FLinearColor(1.0f, 0.7f, 0.1f);
			case ENiagaraDiffKind::Moved:	return FLinearColor(0.25f, 0.55f, 1.0f);
			default:						return TOptional<FLinearColor>();
		}
	}

	// A user parameter that never resolves, e.g. one this side doesn't have, is given up on after this many searches.
	constexpr int32 MaxUserParameterSearches = 5;

	/** Parameter rows are property rows (values, data interfaces) or childless custom rows (objects); hierarchy categories share the naming but always have children. */
	bool IsUserParameterRow(const TSharedRef<IDetailTreeNode>& Node, const TSet<FName>& UserParameterNames, TArray<TSharedRef<IDetailTreeNode>>& OutChildren)
	{
		Node->GetChildren(OutChildren);
		return Node->GetNodeType() == EDetailNodeType::Item && UserParameterNames.Contains(Node->GetNodeName()) && (Node->GetRow().IsValid() || OutChildren.IsEmpty());
	}

	/** Never looks inside a parameter row, whose children are the properties of a data interface or struct and may share the name. */
	TSharedPtr<IDetailTreeNode> FindUserParameterNode(const TArray<TSharedRef<IDetailTreeNode>>& RootNodes, FName Name, const TSet<FName>& UserParameterNames)
	{
		TArray<TSharedRef<IDetailTreeNode>> Pending = RootNodes;
		for (int32 PendingIndex = 0; PendingIndex < Pending.Num(); ++PendingIndex)
		{
			const TSharedRef<IDetailTreeNode> Node = Pending[PendingIndex];
			TArray<TSharedRef<IDetailTreeNode>> Children;
			if (IsUserParameterRow(Node, UserParameterNames, Children))
			{
				if (Node->GetNodeName() == Name)
				{
					return Node;
				}
				continue;
			}
			Pending.Append(Children);
		}
		return nullptr;
	}

	/** Names as the user parameter panel shows them, without the User namespace. */
	TSet<FName> GetUserParameterNames(UNiagaraSystem& System)
	{
		TArray<FNiagaraVariable> UserParameters;
		System.GetExposedParameters().GetUserParameters(UserParameters);
		TSet<FName> Names;
		for (const FNiagaraVariable& UserParameter : UserParameters)
		{
			FString Name = UserParameter.GetName().ToString();
			Name.RemoveFromStart(TEXT("User."));
			Names.Add(FName(Name));
		}
		return Names;
	}

	void GatherChangeChains(const FNiagaraDiffEntry& Entry, TArray<const FNiagaraDiffEntry*>& InOutChain, TArray<TArray<const FNiagaraDiffEntry*>>& OutChains)
	{
		InOutChain.Add(&Entry);
		if (Entry.Kind != ENiagaraDiffKind::Container && !Entry.bCosmetic)
		{
			OutChains.Add(InOutChain);
		}
		for (const TSharedRef<FNiagaraDiffEntry>& Child : Entry.Children)
		{
			GatherChangeChains(*Child, InOutChain, OutChains);
		}
		InOutChain.Pop();
	}
}

void SNiagaraSystemDiffStackPane::Construct(const FArguments& InArgs)
{
	check(InArgs._System);

	bIsCopyOfEditedAsset = InArgs._IsCopyOfEditedAsset;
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
			SNew(SSplitter).Orientation(Orient_Vertical)
			+ SSplitter::Slot().Value(0.4f)
			[
				SAssignNew(PreviewContainer, SBox).Visibility(EVisibility::Collapsed)
			]
			+ SSplitter::Slot().Value(0.6f)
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
		]
	];

	SelectAll();
}

SNiagaraSystemDiffStackPane::~SNiagaraSystemDiffStackPane()
{
	SetPreviewEnabled(false);
	if (SystemViewModel.IsValid())
	{
		SystemViewModel->Cleanup();
	}
}

void SNiagaraSystemDiffStackPane::Focus(const FNiagaraDiffStackFocus& InFocus)
{
	using namespace SNiagaraSystemDiffStackPanePrivate;

	const TSharedPtr<FNiagaraEmitterHandleViewModel> FocusedEmitterHandle = UE::Niagara::Diff::FindFocusEmitterHandle(*SystemViewModel, InFocus);
	bFocusTargetsEmitter = !InFocus.IsEmpty() && !InFocus.bTargetsSystem;
	FocusedEmitterHandleId = FocusedEmitterHandle.IsValid() ? FocusedEmitterHandle->GetId() : FGuid();
	UpdatePreviewIsolation();

	// User parameters live in their own panel in the system editor rather than in the stack.
	const bool bShowUserParameters = InFocus.Section == ENiagaraDiffStackSection::UserParameters;
	ContentSwitcher->SetActiveWidgetIndex(bShowUserParameters ? UserParametersViewIndex : StackViewIndex);

	ClearUserParameterHighlight();
	HighlightedUserParameter = bShowUserParameters ? FName(InFocus.PropertyName) : NAME_None;
	if (bShowUserParameters)
	{
		UserParameterSearchesLeft = MaxUserParameterSearches;
		if (!UserParameterHighlightTimer.IsValid())
		{
			UserParameterHighlightTimer = RegisterActiveTimer(0.1f, FWidgetActiveTimerDelegate::CreateSP(this, &SNiagaraSystemDiffStackPane::UpdateUserParameterHighlight));
		}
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

void SNiagaraSystemDiffStackPane::MarkChanges(const FNiagaraDiffEntry& Root, bool bIsOldSide)
{
	using namespace SNiagaraSystemDiffStackPanePrivate;

	TArray<TArray<const FNiagaraDiffEntry*>> Chains;
	TArray<const FNiagaraDiffEntry*> Chain;
	for (const TSharedRef<FNiagaraDiffEntry>& Child : Root.Children)
	{
		GatherChangeChains(*Child, Chain, Chains);
	}

	ChangeColors.Reset();
	TMap<TObjectKey<UNiagaraStackEntry>, FLinearColor> ParentColors;
	for (const TArray<const FNiagaraDiffEntry*>& ChangeChain : Chains)
	{
		const TOptional<FLinearColor> Color = GetKindColor(ChangeChain.Last()->Kind, bIsOldSide);
		const FNiagaraDiffStackFocus ChangeFocus = UE::Niagara::Diff::MakeStackFocus(ChangeChain);
		// User parameters are shown in their own panel, which highlights the selected one instead.
		if (!Color.IsSet() || ChangeFocus.Section == ENiagaraDiffStackSection::UserParameters)
		{
			continue;
		}
		UNiagaraStackEntry* OwnerRoot = UE::Niagara::Diff::FindFocusOwnerRoot(*SystemViewModel, ChangeFocus);
		UNiagaraStackEntry* Row = OwnerRoot ? UE::Niagara::Diff::FindFocusRow(*OwnerRoot, ChangeFocus) : nullptr;
		if (Row == nullptr)
		{
			continue;
		}
		ChangeColors.Add(Row, Color.GetValue());
		for (UNiagaraStackEntry* Parent = Row->GetTypedOuter<UNiagaraStackEntry>(); Parent != nullptr && Parent != OwnerRoot; Parent = Parent->GetTypedOuter<UNiagaraStackEntry>())
		{
			ParentColors.FindOrAdd(Parent, Color.GetValue().CopyWithNewOpacity(ParentMarkerOpacity));
		}
	}
	for (const TPair<TObjectKey<UNiagaraStackEntry>, FLinearColor>& ParentColor : ParentColors)
	{
		ChangeColors.FindOrAdd(ParentColor.Key, ParentColor.Value);
	}

	SystemViewModel->GetSelectionViewModel()->GetSelectionStackViewModel()->OnGetRowHighlightColor().BindSP(this, &SNiagaraSystemDiffStackPane::GetChangeColor);
}

void SNiagaraSystemDiffStackPane::SetPreviewEnabled(bool bEnabled)
{
	using namespace SNiagaraSystemDiffStackPanePrivate;

	if (bEnabled == PreviewViewport.IsValid() || !PreviewContainer.IsValid())
	{
		return;
	}

	if (!bEnabled)
	{
		PreviewViewport->SetPreviewComponent(nullptr);
		if (UNiagaraComponent* Component = PreviewComponent.Get())
		{
			Component->DestroyComponent();
		}
		PreviewComponent.Reset();
		PreviewViewport.Reset();
		PreviewContainer->SetContent(SNullWidget::NullWidget);
		PreviewContainer->SetVisibility(EVisibility::Collapsed);
		UpdatePreviewIsolation();
		return;
	}

	// Simulates the pane's isolated copy, never the diffed asset, with the same component setup as the system editor's preview.
	// Compiling can rewrite a loaded revision's rapid iteration parameters, and it's diffed directly rather than through a copy, so it's left alone if it can run.
	UNiagaraSystem& System = SystemViewModel->GetSystem();
	if (bIsCopyOfEditedAsset || !System.IsReadyToRun())
	{
		System.RequestCompile(false);
	}
	UNiagaraComponent* Component = NewObject<UNiagaraComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Component->CastShadow = 1;
	Component->bCastDynamicShadow = 1;
	Component->SetAllowScalability(false);
	Component->SetForceSolo(true);
	Component->SetRandomSeedOffset(0);
	Component->SetAsset(&System);
	Component->Activate(true);
	PreviewComponent = Component;

	PreviewViewport = SNew(SNiagaraSimCacheViewport);
	PreviewViewport->SetPreviewComponent(Component);
	PreviewViewport->GetViewportClient()->SetViewLocationForOrbiting(FVector::ZeroVector, PreviewCameraDistance);
	PreviewContainer->SetContent(PreviewViewport.ToSharedRef());
	PreviewContainer->SetVisibility(EVisibility::Visible);
	UpdatePreviewIsolation();
}

void SNiagaraSystemDiffStackPane::SetPreviewPaused(bool bPaused)
{
	if (UNiagaraComponent* Component = PreviewComponent.Get())
	{
		Component->SetPaused(bPaused);
	}
}

void SNiagaraSystemDiffStackPane::RestartPreview()
{
	if (UNiagaraComponent* Component = PreviewComponent.Get())
	{
		Component->ResetSystem();
	}
}

void SNiagaraSystemDiffStackPane::SetPreviewIsolatesFocus(bool bIsolate)
{
	bPreviewIsolatesFocus = bIsolate;
	UpdatePreviewIsolation();
}

void SNiagaraSystemDiffStackPane::UpdatePreviewIsolation()
{
	const bool bIsolate = bPreviewIsolatesFocus && bFocusTargetsEmitter && PreviewComponent.IsValid();
	if (!bIsolate && !SystemViewModel->GetSystem().GetIsolateEnabled())
	{
		return;
	}
	TArray<FGuid> IsolatedEmitterHandleIds;
	if (bIsolate && FocusedEmitterHandleId.IsValid())
	{
		IsolatedEmitterHandleIds.Add(FocusedEmitterHandleId);
	}
	SystemViewModel->IsolateEmitters(IsolatedEmitterHandleIds);
	// IsolateEmitters disables isolation when no id matches, but an emitter missing on this side should render nothing.
	SystemViewModel->SetSystenIsolationEnabled(bIsolate);
}

TSharedPtr<FEditorViewportClient> SNiagaraSystemDiffStackPane::GetPreviewViewportClient() const
{
	return PreviewViewport.IsValid() ? PreviewViewport->GetViewportClient() : nullptr;
}

TOptional<FLinearColor> SNiagaraSystemDiffStackPane::GetChangeColor(const UNiagaraStackEntry& StackEntry) const
{
	const FLinearColor* Color = ChangeColors.Find(&StackEntry);
	return Color ? *Color : TOptional<FLinearColor>();
}

UNiagaraStackEntry* SNiagaraSystemDiffStackPane::FindRowForFocus(const FNiagaraDiffStackFocus& InFocus) const
{
	UNiagaraStackEntry* OwnerRoot = UE::Niagara::Diff::FindFocusOwnerRoot(*SystemViewModel, InFocus);
	return OwnerRoot ? UE::Niagara::Diff::FindFocusRow(*OwnerRoot, InFocus) : nullptr;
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
	DetailsView->RegisterInstancedCustomPropertyLayout(UNiagaraSystem::StaticClass(), FOnGetDetailCustomizationInstance::CreateStatic(&FNiagaraSystemUserParameterDetails::MakeInstance));
	DetailsView->SetIsPropertyEditingEnabledDelegate(FIsPropertyEditingEnabled::CreateLambda([]() { return false; }));
	DetailsView->SetObject(&System);
	UserParametersDetailsView = DetailsView;
	return DetailsView;
}

EActiveTimerReturnType SNiagaraSystemDiffStackPane::UpdateUserParameterHighlight(double InCurrentTime, float InDeltaTime)
{
	using namespace SNiagaraSystemDiffStackPanePrivate;

	if (HighlightedUserParameter.IsNone() || !UserParametersDetailsView.IsValid())
	{
		UserParameterHighlightTimer.Reset();
		return EActiveTimerReturnType::Stop;
	}

	// While the row exists this is only a check; the details view drops the node, and its highlight, whenever it rebuilds.
	if (const TSharedPtr<FDetailTreeNode> Node = HighlightedUserParameterNode.Pin())
	{
		if (!Node->IsHighlighted())
		{
			Node->SetIsHighlighted(true);
		}
		return EActiveTimerReturnType::Continue;
	}
	if (bFoundUserParameterNode)
	{
		bFoundUserParameterNode = false;
		UserParameterSearchesLeft = MaxUserParameterSearches;
	}
	if (UserParameterSearchesLeft <= 0)
	{
		UserParameterHighlightTimer.Reset();
		return EActiveTimerReturnType::Stop;
	}
	--UserParameterSearchesLeft;

	// A parameter this side doesn't have has no row, and searching anyway could land on a same-named child property.
	const TSet<FName> UserParameterNames = GetUserParameterNames(SystemViewModel->GetSystem());
	if (!UserParameterNames.Contains(HighlightedUserParameter))
	{
		UserParameterHighlightTimer.Reset();
		return EActiveTimerReturnType::Stop;
	}

	// The user parameter builder names each row's node after its parameter, without the User namespace.
	if (const TSharedPtr<IDetailTreeNode> Found = FindUserParameterNode(UserParametersDetailsView->GetRootTreeNodes(), HighlightedUserParameter, UserParameterNames))
	{
		// Every node a details view hands out is an FDetailTreeNode, which is where highlighting lives.
		const TSharedRef<FDetailTreeNode> FoundNode = StaticCastSharedRef<FDetailTreeNode>(Found.ToSharedRef());
		FoundNode->SetIsHighlighted(true);
		HighlightedUserParameterNode = FoundNode;
		bFoundUserParameterNode = true;
	}
	return EActiveTimerReturnType::Continue;
}

void SNiagaraSystemDiffStackPane::ClearUserParameterHighlight()
{
	if (const TSharedPtr<FDetailTreeNode> Node = HighlightedUserParameterNode.Pin())
	{
		Node->SetIsHighlighted(false);
	}
	HighlightedUserParameterNode.Reset();
	bFoundUserParameterNode = false;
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
