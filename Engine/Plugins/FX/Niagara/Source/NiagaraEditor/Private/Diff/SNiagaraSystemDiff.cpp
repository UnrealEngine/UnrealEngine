// Copyright Epic Games, Inc. All Rights Reserved.

#include "Diff/SNiagaraSystemDiff.h"

#include "AssetRegistry/PackageReader.h"
#include "Diff/NiagaraDiffApply.h"
#include "Diff/NiagaraDiffAssetLoading.h"
#include "Diff/NiagaraDiffWindowUtilities.h"
#include "Diff/NiagaraSystemDiffer.h"
#include "Diff/SNiagaraDiffTree.h"
#include "Diff/SNiagaraScriptDiff.h"
#include "Diff/SNiagaraSystemDiffStackPane.h"
#include "EditorViewportClient.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraScratchPadContainer.h"
#include "NiagaraScript.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "UObject/ObjectResource.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SNiagaraSystemDiff"

namespace SNiagaraSystemDiffPrivate
{
	constexpr const TCHAR* ConfigSection = TEXT("NiagaraSystemDiff");

	struct FPreviewCamera
	{
		FVector Location = FVector::ZeroVector;
		FRotator Rotation = FRotator::ZeroRotator;
		FVector LookAt = FVector::ZeroVector;
	};

	TOptional<FPreviewCamera> GetPreviewCamera(const SNiagaraSystemDiffStackPane& Pane)
	{
		const TSharedPtr<FEditorViewportClient> Client = Pane.GetPreviewViewportClient();
		if (!Client.IsValid())
		{
			return TOptional<FPreviewCamera>();
		}
		return FPreviewCamera{ Client->GetViewLocation(), Client->GetViewRotation(), Client->GetLookAtLocation() };
	}

	void SetPreviewCamera(const SNiagaraSystemDiffStackPane& Pane, const TOptional<FPreviewCamera>& Camera)
	{
		const TSharedPtr<FEditorViewportClient> Client = Pane.GetPreviewViewportClient();
		if (Client.IsValid() && Camera.IsSet())
		{
			Client->SetViewLocation(Camera->Location);
			Client->SetViewRotation(Camera->Rotation);
			Client->SetLookAtLocation(Camera->LookAt);
			Client->Invalidate();
		}
	}

	/** Live assets are skipped since their saved file may be out of date. */
	void GatherMissingReferencedPackages(const UPackage& Package, TSet<FString>& OutMissingPackages)
	{
		const FString Filename = Package.GetLoadedPath().GetLocalFullPath();
		FPackageReader Reader;
		TArray<FObjectImport> Imports;
		TArray<FName> ReferencedPackages;
		if (!FPackageName::IsTempPackage(Package.GetName()) || Filename.IsEmpty() || !Reader.OpenPackageFile(Filename) || !Reader.GetImports(Imports) || !Reader.GetSoftPackageReferenceList(ReferencedPackages))
		{
			return;
		}
		for (const FObjectImport& Import : Imports)
		{
			if (Import.OuterIndex.IsNull())
			{
				ReferencedPackages.Add(Import.ObjectName);
			}
		}
		for (const FName ReferencedPackage : ReferencedPackages)
		{
			const FString PackageName = ReferencedPackage.ToString();
			if (!FPackageName::IsScriptPackage(PackageName) && !FPackageName::IsMemoryPackage(PackageName) && !FPackageName::DoesPackageExist(PackageName))
			{
				OutMissingPackages.Add(PackageName);
			}
		}
	}

	/** OwnerEntry is the system or emitter entry above the scratch pads; emitters are found by id, then by name since placeholder systems give each side its own ids. */
	UNiagaraScript* FindScratchPad(UNiagaraSystem& System, const FNiagaraDiffEntry& OwnerEntry, const FString& Name)
	{
		TConstArrayView<TObjectPtr<UNiagaraScript>> Scripts;
		if (OwnerEntry.Category == ENiagaraDiffCategory::System)
		{
			Scripts = System.ScratchPadScripts;
		}
		else if (OwnerEntry.Category == ENiagaraDiffCategory::Emitter)
		{
			const TArray<FNiagaraEmitterHandle>& Handles = System.GetEmitterHandles();
			const FNiagaraEmitterHandle* Handle = Handles.FindByPredicate([&OwnerEntry](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetId() == OwnerEntry.Locator.EmitterHandleId; });
			if (Handle == nullptr)
			{
				const FName EmitterName(*OwnerEntry.Label.ToString());
				Handle = Handles.FindByPredicate([EmitterName](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetName() == EmitterName; });
			}
			const FVersionedNiagaraEmitterData* EmitterData = Handle ? Handle->GetEmitterData() : nullptr;
			if (EmitterData != nullptr && EmitterData->ScratchPads != nullptr)
			{
				Scripts = EmitterData->ScratchPads->Scripts;
			}
		}
		const TObjectPtr<UNiagaraScript>* Script = Scripts.FindByPredicate([&Name](const TObjectPtr<UNiagaraScript>& Candidate) { return Candidate != nullptr && Candidate->GetName() == Name; });
		return Script ? Script->Get() : nullptr;
	}
}

void SNiagaraSystemDiff::Construct(const FArguments& InArgs)
{
	using namespace SNiagaraSystemDiffPrivate;
	using namespace UE::Niagara::Diff;

	OldSystem = InArgs._OldSystem;
	NewSystem = InArgs._NewSystem;
	check(OldSystem && NewSystem);

	Root = InArgs._Root.IsValid() ? InArgs._Root : DiffSystems(*OldSystem, *NewSystem).ToSharedPtr();
	OldDescription = InArgs._OldLabel.IsEmpty() ? FText::Format(LOCTEXT("DescriptionFormat", "{0} ({1})"), GetAssetDisplayText(*OldSystem), GetRevisionText(InArgs._OldRevision)).ToString() : InArgs._OldLabel.ToString();
	NewDescription = InArgs._NewLabel.IsEmpty() ? FText::Format(LOCTEXT("DescriptionFormat", "{0} ({1})"), GetAssetDisplayText(*NewSystem), GetRevisionText(InArgs._NewRevision)).ToString() : InArgs._NewLabel.ToString();
	AssetKind = InArgs._AssetKind;
	OldLabel = InArgs._OldLabel;
	NewLabel = InArgs._NewLabel;

	// Loaded revisions live in temp packages and can't be written to; a precomputed diff, as the emitter window passes, can't be redone after a take.
	const bool bNewIsAsset = !FPackageName::IsTempPackage(NewSystem->GetPackage()->GetName());
	const bool bOldIsAsset = !FPackageName::IsTempPackage(OldSystem->GetPackage()->GetName());
	bCanTake = !InArgs._Root.IsValid() && (bNewIsAsset || bOldIsAsset);
	bTakeIntoNew = bNewIsAsset;

	OldViewSystem = MakeIsolatedCopy(*OldSystem);
	NewViewSystem = MakeIsolatedCopy(*NewSystem);

	GConfig->GetBool(ConfigSection, TEXT("bPreviewEnabled"), bPreviewEnabled, GEditorPerProjectIni);
	GConfig->GetBool(ConfigSection, TEXT("bLinkPreviewCameras"), bLinkPreviewCameras, GEditorPerProjectIni);
	GConfig->GetBool(ConfigSection, TEXT("bIsolatePreviewSelection"), bIsolatePreviewSelection, GEditorPerProjectIni);
	// The toolbar holds the tree's and graphs' toggles, so both are made first.
	const FCanTakeNiagaraDiffEntry CanTakeEntry = bCanTake ? FCanTakeNiagaraDiffEntry::CreateStatic(&UE::Niagara::Diff::CanApplyChanges) : FCanTakeNiagaraDiffEntry();
	const FText RowTakeToolTip = FText::Format(LOCTEXT("TakeRowTooltip", "Make {0} match {1} for this difference, or every difference inside it. Undo reverts it."), FText::FromString(bTakeIntoNew ? NewDescription : OldDescription), FText::FromString(bTakeIntoNew ? OldDescription : NewDescription));
	SAssignNew(DiffTree, SNiagaraDiffTree)
		.OnSelectionChanged(this, &SNiagaraSystemDiff::OnDiffSelectionChanged)
		.OnContextMenuOpening(this, &SNiagaraSystemDiff::MakeTreeContextMenu)
		.CanTake(CanTakeEntry)
		.OnTake(this, &SNiagaraSystemDiff::TakeChain)
		.TakeIntoNew(bTakeIntoNew)
		.TakeToolTip(RowTakeToolTip);
	SAssignNew(ScratchPadGraphs, SNiagaraScriptDiffGraphs).AllowVersionChange(false);

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(4.0f)
		[
			MakeToolbar()
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(4.0f, 0.0f, 4.0f, 4.0f)
		[
			MakePreviewBanner()
		]
		+ SVerticalBox::Slot().FillHeight(1.0f)
		[
			SNew(SSplitter).Orientation(Orient_Horizontal)
			+ SSplitter::Slot().Value(0.4f)
			[
				SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(2.0f)
				[
					DiffTree.ToSharedRef()
				]
			]
			+ SSplitter::Slot().Value(0.6f)
			[
				SAssignNew(PaneSwitcher, SWidgetSwitcher)
				+ SWidgetSwitcher::Slot()
				[
					SNew(SSplitter).Orientation(Orient_Horizontal)
					+ SSplitter::Slot().Value(0.5f)
					[
						SAssignNew(OldPaneBox, SBox)
						[
							MakePane(true)
						]
					]
					+ SSplitter::Slot().Value(0.5f)
					[
						SAssignNew(NewPaneBox, SBox)
						[
							MakePane(false)
						]
					]
				]
				+ SWidgetSwitcher::Slot()
				[
					ScratchPadGraphs.ToSharedRef()
				]
			]
		]
	];

	OldPane->MarkChanges(*Root, true);
	NewPane->MarkChanges(*Root, false);
	OldPane->SetPreviewIsolatesFocus(bIsolatePreviewSelection);
	NewPane->SetPreviewIsolatesFocus(bIsolatePreviewSelection);
	DiffTree->SetRoot(Root.ToSharedRef());
	if (bPreviewEnabled)
	{
		ApplyPreviewEnabled();
	}
}

void SNiagaraSystemDiff::OpenDiffWindow(UNiagaraSystem& OldSystem, UNiagaraSystem& NewSystem, const FRevisionInfo& OldRevision, const FRevisionInfo& NewRevision)
{
	FText WindowTitle = FText::Format(LOCTEXT("SameAssetTitle", "{0} - Niagara System Diff"), FText::FromString(NewSystem.GetName()));
	if (OldSystem.GetName() != NewSystem.GetName())
	{
		WindowTitle = FText::Format(LOCTEXT("TwoAssetTitle", "{0} vs {1} - Niagara System Diff"), FText::FromString(OldSystem.GetName()), FText::FromString(NewSystem.GetName()));
	}

	const TSharedRef<SWindow> Window = SNew(SWindow).Title(WindowTitle).ClientSize(FVector2f(1600.0f, 900.0f));
	Window->SetContent(SNew(SNiagaraSystemDiff).OldSystem(&OldSystem).NewSystem(&NewSystem).OldRevision(OldRevision).NewRevision(NewRevision));
	UE::Niagara::Diff::ShowDiffWindow(Window);
}

bool SNiagaraSystemDiff::CanDiffAgainstSaved(const UNiagaraSystem& System)
{
	return UE::Niagara::Diff::CanDiffAgainstSaved(System);
}

void SNiagaraSystemDiff::OpenDiffAgainstSaved(UNiagaraSystem& System)
{
	UNiagaraSystem* SavedSystem = CanDiffAgainstSaved(System) ? UE::Niagara::Diff::LoadSystemCopy(FSoftObjectPath(&System)) : nullptr;
	if (SavedSystem == nullptr)
	{
		return;
	}
	OpenDiffWindow(*SavedSystem, System, UE::Niagara::Diff::MakeSavedRevision(System), FRevisionInfo::InvalidRevision());
}

void SNiagaraSystemDiff::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(OldSystem);
	Collector.AddReferencedObject(NewSystem);
	Collector.AddReferencedObject(OldViewSystem);
	Collector.AddReferencedObject(NewViewSystem);
}

TSharedRef<SNiagaraSystemDiffStackPane> SNiagaraSystemDiff::MakePane(bool bIsOldSide)
{
	const FText& Label = bIsOldSide ? OldLabel : NewLabel;
	const UNiagaraSystem* System = bIsOldSide ? OldSystem : NewSystem;
	UNiagaraSystem* ViewSystem = bIsOldSide ? OldViewSystem : NewViewSystem;
	const FText TitleFormat = bIsOldSide ? LOCTEXT("OldPaneTitle", "Old: {0}") : LOCTEXT("NewPaneTitle", "New: {0}");
	TSharedRef<SNiagaraSystemDiffStackPane> Pane = SNew(SNiagaraSystemDiffStackPane)
		.System(ViewSystem)
		.IsCopyOfEditedAsset(ViewSystem != System)
		.Title(FText::Format(TitleFormat, FText::FromString(bIsOldSide ? OldDescription : NewDescription)))
		.TitleToolTip(Label.IsEmpty() ? FText::FromString(System->GetPathName()) : Label);
	(bIsOldSide ? OldPane : NewPane) = Pane;
	return Pane;
}

void SNiagaraSystemDiff::RefreshAfterEdit()
{
	using namespace SNiagaraSystemDiffPrivate;
	using namespace UE::Niagara::Diff;

	Root = DiffSystems(*OldSystem, *NewSystem);
	SelectedChain.Reset();
	// The graphs show the view copies' scratch pads, and those copies are about to be replaced.
	ScratchPadGraphs->SetScripts(nullptr, nullptr, FText::GetEmpty(), FText::GetEmpty(), FGuid(), FGuid());
	ScratchPadGraphsEntry = nullptr;
	PaneSwitcher->SetActiveWidgetIndex(0);

	// Taken before the panes are rebuilt, as a rebuilt preview starts from the default camera.
	const TOptional<FPreviewCamera> OldCamera = GetPreviewCamera(*OldPane);
	const TOptional<FPreviewCamera> NewCamera = GetPreviewCamera(*NewPane);
	RebuildPaneFromAsset(true);
	RebuildPaneFromAsset(false);

	OldPane->MarkChanges(*Root, true);
	NewPane->MarkChanges(*Root, false);
	OldPane->SetPreviewIsolatesFocus(bIsolatePreviewSelection);
	NewPane->SetPreviewIsolatesFocus(bIsolatePreviewSelection);
	DiffTree->SetRoot(Root.ToSharedRef());
	if (bPreviewEnabled)
	{
		ApplyPreviewEnabled();
		SetPreviewCamera(*OldPane, OldCamera);
		SetPreviewCamera(*NewPane, NewCamera);
		// A rebuilt preview starts from the beginning, so both restart to stay in step, unpaused.
		RestartPreview();
	}
}

void SNiagaraSystemDiff::RebuildPaneFromAsset(bool bIsOldSide)
{
	UNiagaraSystem& System = bIsOldSide ? *OldSystem : *NewSystem;
	TObjectPtr<UNiagaraSystem>& ViewSystem = bIsOldSide ? OldViewSystem : NewViewSystem;
	// A loaded revision is shown directly and can't change.
	if (ViewSystem == &System)
	{
		return;
	}
	ViewSystem = UE::Niagara::Diff::MakeIsolatedCopy(System);
	(bIsOldSide ? OldPaneBox : NewPaneBox)->SetContent(MakePane(bIsOldSide));
}

void SNiagaraSystemDiff::TakeChains(TConstArrayView<TArray<const FNiagaraDiffEntry*>> Chains)
{
	using namespace UE::Niagara::Diff;

	// Reading a project asset through a view model would change its compile state under any editor open on it, so a source that is one is read from a copy, which keeps every id the diff found.
	const TStrongObjectPtr<UNiagaraSystem> Source(MakeIsolatedCopy(bTakeIntoNew ? *OldSystem : *NewSystem));
	TArray<FText> Errors;
	{
		const FScopedTransaction Transaction(LOCTEXT("TakeTransaction", "Take Changes from Diff"));
		FDiffApplyContext Context;
		Context.OldSystem = bTakeIntoNew ? Source.Get() : OldSystem.Get();
		Context.NewSystem = bTakeIntoNew ? NewSystem.Get() : Source.Get();
		Context.bApplyToNew = bTakeIntoNew;
		ApplyChanges(Chains, Context, Errors);
		for (const TWeakObjectPtr<UNiagaraScript>& ScratchPad : Context.ReplacedScratchPads)
		{
			ReplacedScratchPads.AddUnique(ScratchPad);
		}
	}
	if (!Errors.IsEmpty())
	{
		const TArray<FText> Shown(Errors.GetData(), FMath::Min(Errors.Num(), 4));
		FNotificationInfo Info(FText::Format(LOCTEXT("TakeErrors", "{0} {0}|plural(one=change,other=changes) couldn't be taken:\n{1}"), Errors.Num(), FText::Join(FText::FromString(TEXT("\n")), Shown)));
		Info.ExpireDuration = 8.0f;
		Info.bUseLargeFont = false;
		if (TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Notification->SetCompletionState(SNotificationItem::CS_Fail);
		}
	}
	RefreshAfterEdit();
}

FReply SNiagaraSystemDiff::TakeSelected()
{
	if (CanTakeSelected())
	{
		const TArray<const FNiagaraDiffEntry*> Chain = SelectedChain;
		TakeChains(MakeArrayView(&Chain, 1));
	}
	return FReply::Handled();
}

void SNiagaraSystemDiff::TakeChain(TConstArrayView<const FNiagaraDiffEntry*> Chain)
{
	// Copied, as taking replaces the diff the chain points into.
	const TArray<const FNiagaraDiffEntry*> ChainCopy(Chain);
	TakeChains(MakeArrayView(&ChainCopy, 1));
}

FReply SNiagaraSystemDiff::TakeAll()
{
	TArray<TArray<const FNiagaraDiffEntry*>> Chains;
	for (const TSharedRef<FNiagaraDiffEntry>& Child : Root->Children)
	{
		Chains.Add({ &Child.Get() });
	}
	TakeChains(Chains);
	return FReply::Handled();
}

bool SNiagaraSystemDiff::CanTakeAll() const
{
	return Root.IsValid() && Root->CountDifferences(false) > 0;
}

FText SNiagaraSystemDiff::GetTakeAllToolTip() const
{
	return FText::Format(LOCTEXT("TakeAllTooltip", "Make {0} match {1} for every difference that can be taken. Undo reverts it."), FText::FromString(bTakeIntoNew ? NewDescription : OldDescription), FText::FromString(bTakeIntoNew ? OldDescription : NewDescription));
}

bool SNiagaraSystemDiff::CanTakeSelected() const
{
	FText Reason;
	return bCanTake && UE::Niagara::Diff::CanApplyChanges(SelectedChain, Reason);
}

FText SNiagaraSystemDiff::GetTakeSelectedText() const
{
	return bTakeIntoNew ? LOCTEXT("TakeOld", "Take Old") : LOCTEXT("TakeNew", "Take New");
}

FText SNiagaraSystemDiff::GetTakeSelectedToolTip() const
{
	FText Reason;
	if (!UE::Niagara::Diff::CanApplyChanges(SelectedChain, Reason))
	{
		return Reason;
	}
	return FText::Format(LOCTEXT("TakeSelectedTooltip", "Make {0} match {1} for the selected difference, or every difference inside it. Undo reverts it."), FText::FromString(bTakeIntoNew ? NewDescription : OldDescription), FText::FromString(bTakeIntoNew ? OldDescription : NewDescription));
}

EVisibility SNiagaraSystemDiff::GetTakeVisibility() const
{
	return bCanTake ? EVisibility::Visible : EVisibility::Collapsed;
}

TSharedPtr<SWidget> SNiagaraSystemDiff::MakeTreeContextMenu()
{
	if (!bCanTake)
	{
		return nullptr;
	}
	FMenuBuilder MenuBuilder(true, nullptr);
	MenuBuilder.AddMenuEntry(
		GetTakeSelectedText(),
		GetTakeSelectedToolTip(),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SNiagaraSystemDiff::OnTakeSelectedFromMenu), FCanExecuteAction::CreateSP(this, &SNiagaraSystemDiff::CanTakeSelected))
	);
	return MenuBuilder.MakeWidget();
}

bool SNiagaraSystemDiff::MatchesContext(const FTransactionContext& InContext, const TArray<TPair<UObject*, FTransactionObjectEvent>>& TransactionObjectContexts) const
{
	// Rebuilding takes a moment, so only undos that touched a side that's a project asset refresh it; loaded revisions can't change.
	const UPackage* OldPackage = OldViewSystem != OldSystem ? OldSystem->GetPackage() : nullptr;
	const UPackage* NewPackage = NewViewSystem != NewSystem ? NewSystem->GetPackage() : nullptr;
	return bCanTake && TransactionObjectContexts.ContainsByPredicate([OldPackage, NewPackage](const TPair<UObject*, FTransactionObjectEvent>& Context) { return Context.Key && (Context.Key->GetPackage() == OldPackage || Context.Key->GetPackage() == NewPackage); });
}

void SNiagaraSystemDiff::PostUndo(bool bSuccess)
{
	if (bCanTake)
	{
		UE::Niagara::Diff::ResetOpenScratchPads(bTakeIntoNew ? *NewSystem : *OldSystem, ReplacedScratchPads);
		RefreshAfterEdit();
	}
}

void SNiagaraSystemDiff::PostRedo(bool bSuccess)
{
	PostUndo(bSuccess);
}

void SNiagaraSystemDiff::OnDiffSelectionChanged(TConstArrayView<const FNiagaraDiffEntry*> Chain)
{
	SelectedChain = TArray<const FNiagaraDiffEntry*>(Chain);
	// Chain is the owner, the scratch pads container, then a scratch pad.
	const int32 ScratchPadsIndex = Chain.IndexOfByPredicate([](const FNiagaraDiffEntry* Link) { return Link->Category == ENiagaraDiffCategory::ScratchPad; });
	const FNiagaraDiffEntry* ScratchPadEntry = ScratchPadsIndex > 0 && Chain.IsValidIndex(ScratchPadsIndex + 1) ? Chain[ScratchPadsIndex + 1] : nullptr;
	if (ScratchPadEntry != nullptr && ShowScratchPad(*Chain[ScratchPadsIndex - 1], *ScratchPadEntry))
	{
		ScratchPadGraphs->Focus(Chain);
		return;
	}

	PaneSwitcher->SetActiveWidgetIndex(0);
	const FNiagaraDiffStackFocus Focus = UE::Niagara::Diff::MakeStackFocus(Chain);
	OldPane->Focus(Focus);
	NewPane->Focus(Focus);
}

bool SNiagaraSystemDiff::ShowScratchPad(const FNiagaraDiffEntry& OwnerEntry, const FNiagaraDiffEntry& ScratchPadEntry)
{
	using namespace SNiagaraSystemDiffPrivate;

	if (&ScratchPadEntry != ScratchPadGraphsEntry)
	{
		const FString Name = ScratchPadEntry.Label.ToString();
		UNiagaraScript* OldScript = ScratchPadEntry.Kind == ENiagaraDiffKind::Added ? nullptr : FindScratchPad(*OldViewSystem, OwnerEntry, Name);
		UNiagaraScript* NewScript = ScratchPadEntry.Kind == ENiagaraDiffKind::Removed ? nullptr : FindScratchPad(*NewViewSystem, OwnerEntry, Name);
		const bool bHasExpectedSides = ScratchPadEntry.Kind == ENiagaraDiffKind::Added ? NewScript != nullptr : ScratchPadEntry.Kind == ENiagaraDiffKind::Removed ? OldScript != nullptr : OldScript != nullptr && NewScript != nullptr;
		if (!bHasExpectedSides)
		{
			return false;
		}
		const FText TitleFormat = LOCTEXT("ScratchPadTitleFormat", "{0} in {1}");
		ScratchPadGraphs->SetScripts(OldScript, NewScript, FText::Format(TitleFormat, ScratchPadEntry.Label, FText::FromString(OldDescription)), FText::Format(TitleFormat, ScratchPadEntry.Label, FText::FromString(NewDescription)), FGuid(), FGuid());
		if (ScratchPadEntry.Kind == ENiagaraDiffKind::Container)
		{
			ScratchPadGraphs->SetDiff(ScratchPadEntry);
		}
		else
		{
			ScratchPadGraphs->SetWholeScriptDiff();
		}
		ScratchPadGraphsEntry = &ScratchPadEntry;
	}
	PaneSwitcher->SetActiveWidgetIndex(1);
	return true;
}

bool SNiagaraSystemDiff::IsShowingScratchPad() const
{
	return PaneSwitcher->GetActiveWidgetIndex() == 1;
}

TSharedPtr<SNiagaraScriptDiffGraphs> SNiagaraSystemDiff::GetShownScratchPadGraphs() const
{
	return IsShowingScratchPad() ? ScratchPadGraphs : nullptr;
}

EVisibility SNiagaraSystemDiff::GetScratchPadControlsVisibility() const
{
	return IsShowingScratchPad() ? EVisibility::Visible : EVisibility::Collapsed;
}
FString SNiagaraSystemDiff::GetReferencerName() const
{
	return TEXT("SNiagaraSystemDiff");
}

TSharedRef<SWidget> SNiagaraSystemDiff::MakeToolbar()
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth()
		[
			DiffTree->MakeNavigationButtons()
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(4.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SButton)
			.Text(LOCTEXT("CopyAsText", "Copy as Text"))
			.ToolTipText(LOCTEXT("CopyAsTextTooltip", "Copy the visible differences to the clipboard as an indented text list."))
			.OnClicked(this, &SNiagaraSystemDiff::CopyAsText)
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(12.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SButton)
			.Text(this, &SNiagaraSystemDiff::GetTakeSelectedText)
			.ToolTipText(this, &SNiagaraSystemDiff::GetTakeSelectedToolTip)
			.IsEnabled(this, &SNiagaraSystemDiff::CanTakeSelected)
			.Visibility(this, &SNiagaraSystemDiff::GetTakeVisibility)
			.OnClicked(this, &SNiagaraSystemDiff::TakeSelected)
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(4.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SButton)
			.Text(LOCTEXT("TakeAll", "Take All"))
			.ToolTipText(this, &SNiagaraSystemDiff::GetTakeAllToolTip)
			.IsEnabled(this, &SNiagaraSystemDiff::CanTakeAll)
			.Visibility(this, &SNiagaraSystemDiff::GetTakeVisibility)
			.OnClicked(this, &SNiagaraSystemDiff::TakeAll)
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12.0f, 0.0f, 0.0f, 0.0f)
		[
			DiffTree->MakeShowCosmeticToggle()
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SBox).Visibility(this, &SNiagaraSystemDiff::GetScratchPadControlsVisibility)
			[
				ScratchPadGraphs->MakeLinkViewsToggle()
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SCheckBox)
			.IsChecked(this, &SNiagaraSystemDiff::GetPreviewState)
			.OnCheckStateChanged(this, &SNiagaraSystemDiff::OnPreviewChanged)
			.ToolTipText(LOCTEXT("PreviewTooltip", "Play both versions side by side. Off by default because it compiles and simulates both systems."))
			[
				SNew(STextBlock).Text(LOCTEXT("Preview", "Preview"))
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(4.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SButton)
			.Text(this, &SNiagaraSystemDiff::GetPausePreviewText)
			.OnClicked(this, &SNiagaraSystemDiff::TogglePreviewPaused)
			.Visibility(this, &SNiagaraSystemDiff::GetPreviewControlsVisibility)
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(4.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SButton)
			.Text(LOCTEXT("RestartPreview", "Restart"))
			.ToolTipText(LOCTEXT("RestartPreviewTooltip", "Restart both previews together."))
			.OnClicked(this, &SNiagaraSystemDiff::RestartPreview)
			.Visibility(this, &SNiagaraSystemDiff::GetPreviewControlsVisibility)
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SCheckBox)
			.IsChecked(this, &SNiagaraSystemDiff::GetLinkPreviewCamerasState)
			.OnCheckStateChanged(this, &SNiagaraSystemDiff::OnLinkPreviewCamerasChanged)
			.Visibility(this, &SNiagaraSystemDiff::GetPreviewControlsVisibility)
			.ToolTipText(LOCTEXT("LinkPreviewCamerasTooltip", "Move both preview cameras together."))
			[
				SNew(STextBlock).Text(LOCTEXT("LinkPreviewCameras", "Link cameras"))
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SCheckBox)
			.IsChecked(this, &SNiagaraSystemDiff::GetIsolatePreviewSelectionState)
			.OnCheckStateChanged(this, &SNiagaraSystemDiff::OnIsolatePreviewSelectionChanged)
			.Visibility(this, &SNiagaraSystemDiff::GetPreviewControlsVisibility)
			.ToolTipText(LOCTEXT("IsolatePreviewSelectionTooltip", "Only render the emitter of the selected difference. A side that doesn't have that emitter renders nothing."))
			[
				SNew(STextBlock).Text(LOCTEXT("IsolatePreviewSelection", "Isolate selection"))
			]
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).HAlign(HAlign_Right).VAlign(VAlign_Center).Padding(0.0f, 0.0f, 4.0f, 0.0f)
		[
			SNew(STextBlock).Text(DiffTree.ToSharedRef(), &SNiagaraDiffTree::GetSummaryText)
		];
}

FReply SNiagaraSystemDiff::CopyAsText() const
{
	FPlatformApplicationMisc::ClipboardCopy(*UE::Niagara::Diff::BuildTextReport(*Root, *AssetKind, OldDescription, NewDescription, DiffTree->IsShowingCosmetic()));
	return FReply::Handled();
}

ECheckBoxState SNiagaraSystemDiff::GetPreviewState() const
{
	return bPreviewEnabled ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraSystemDiff::OnPreviewChanged(ECheckBoxState NewState)
{
	bPreviewEnabled = NewState == ECheckBoxState::Checked;
	GConfig->SetBool(SNiagaraSystemDiffPrivate::ConfigSection, TEXT("bPreviewEnabled"), bPreviewEnabled, GEditorPerProjectIni);
	ApplyPreviewEnabled();
}

void SNiagaraSystemDiff::ApplyPreviewEnabled()
{
	bPreviewPaused = false;
	OldPane->SetPreviewEnabled(bPreviewEnabled);
	NewPane->SetPreviewEnabled(bPreviewEnabled);
	if (bPreviewEnabled && !MissingPreviewAssets.IsSet())
	{
		TSet<FString> MissingPackages;
		SNiagaraSystemDiffPrivate::GatherMissingReferencedPackages(*OldSystem->GetPackage(), MissingPackages);
		SNiagaraSystemDiffPrivate::GatherMissingReferencedPackages(*NewSystem->GetPackage(), MissingPackages);
		MissingPreviewAssets = MissingPackages.Array();
		MissingPreviewAssets->Sort();
	}
	StartPreviewCameraSync();
}

TSharedRef<SWidget> SNiagaraSystemDiff::MakePreviewBanner()
{
	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Padding(FMargin(6.0f, 4.0f))
		.Visibility(this, &SNiagaraSystemDiff::GetPreviewControlsVisibility)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
				[
					SNew(SImage).Image(FAppStyle::GetBrush("Icons.Info")).ColorAndOpacity(FSlateColor::UseForeground())
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
				[
					SNew(STextBlock).AutoWrapText(true).Text(LOCTEXT("PreviewExpectations", "Both previews use the materials, meshes and other referenced assets as they are in the project now, so an older revision may not look as it did. Emitters that aren't deterministic, such as GPU emitters, can differ between runs."))
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f, 0.0f, 0.0f)
			[
				SNew(SHorizontalBox).Visibility(this, &SNiagaraSystemDiff::GetMissingPreviewAssetsVisibility)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
				[
					SNew(SImage).Image(FAppStyle::GetBrush("Icons.Warning"))
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
				[
					SNew(STextBlock).AutoWrapText(true).Text(this, &SNiagaraSystemDiff::GetMissingPreviewAssetsText)
				]
			]
		];
}

FText SNiagaraSystemDiff::GetMissingPreviewAssetsText() const
{
	const int32 NumMissing = MissingPreviewAssets.IsSet() ? MissingPreviewAssets->Num() : 0;
	return FText::Format(LOCTEXT("MissingPreviewAssets", "{0} referenced {0}|plural(one=asset no longer exists,other=assets no longer exist), so the preview renders without {0}|plural(one=it,other=them): {1}"), NumMissing, FText::FromString(NumMissing > 0 ? FString::Join(MissingPreviewAssets.GetValue(), TEXT(", ")) : FString()));
}

EVisibility SNiagaraSystemDiff::GetMissingPreviewAssetsVisibility() const
{
	return MissingPreviewAssets.IsSet() && !MissingPreviewAssets->IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed;
}

ECheckBoxState SNiagaraSystemDiff::GetIsolatePreviewSelectionState() const
{
	return bIsolatePreviewSelection ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraSystemDiff::OnIsolatePreviewSelectionChanged(ECheckBoxState NewState)
{
	bIsolatePreviewSelection = NewState == ECheckBoxState::Checked;
	GConfig->SetBool(SNiagaraSystemDiffPrivate::ConfigSection, TEXT("bIsolatePreviewSelection"), bIsolatePreviewSelection, GEditorPerProjectIni);
	OldPane->SetPreviewIsolatesFocus(bIsolatePreviewSelection);
	NewPane->SetPreviewIsolatesFocus(bIsolatePreviewSelection);
}

ECheckBoxState SNiagaraSystemDiff::GetLinkPreviewCamerasState() const
{
	return bLinkPreviewCameras ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraSystemDiff::OnLinkPreviewCamerasChanged(ECheckBoxState NewState)
{
	bLinkPreviewCameras = NewState == ECheckBoxState::Checked;
	GConfig->SetBool(SNiagaraSystemDiffPrivate::ConfigSection, TEXT("bLinkPreviewCameras"), bLinkPreviewCameras, GEditorPerProjectIni);
	StartPreviewCameraSync();
}

void SNiagaraSystemDiff::StartPreviewCameraSync()
{
	if (!bPreviewEnabled || !bLinkPreviewCameras || PreviewCameraSyncTimer.IsValid())
	{
		return;
	}
	const TSharedPtr<FEditorViewportClient> OldClient = OldPane->GetPreviewViewportClient();
	const TSharedPtr<FEditorViewportClient> NewClient = NewPane->GetPreviewViewportClient();
	if (!OldClient.IsValid() || !NewClient.IsValid())
	{
		return;
	}

	// The cameras may have drifted apart while unlinked, so the new side snaps to the old one before following either.
	LastPreviewCameraLocation = OldClient->GetViewLocation();
	LastPreviewCameraRotation = OldClient->GetViewRotation();
	LastPreviewCameraLookAt = OldClient->GetLookAtLocation();
	NewClient->SetViewLocation(LastPreviewCameraLocation);
	NewClient->SetViewRotation(LastPreviewCameraRotation);
	NewClient->SetLookAtLocation(LastPreviewCameraLookAt);
	NewClient->Invalidate();
	PreviewCameraSyncTimer = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SNiagaraSystemDiff::SyncPreviewCameras));
}

EVisibility SNiagaraSystemDiff::GetPreviewControlsVisibility() const
{
	return bPreviewEnabled ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SNiagaraSystemDiff::GetPausePreviewText() const
{
	return bPreviewPaused ? LOCTEXT("ResumePreview", "Resume") : LOCTEXT("PausePreview", "Pause");
}

FReply SNiagaraSystemDiff::TogglePreviewPaused()
{
	bPreviewPaused = !bPreviewPaused;
	OldPane->SetPreviewPaused(bPreviewPaused);
	NewPane->SetPreviewPaused(bPreviewPaused);
	return FReply::Handled();
}

FReply SNiagaraSystemDiff::RestartPreview()
{
	// Resetting a component also unpauses it.
	bPreviewPaused = false;
	OldPane->RestartPreview();
	NewPane->RestartPreview();
	return FReply::Handled();
}

bool SNiagaraSystemDiff::HasPreviewCameraMoved(const FEditorViewportClient& ViewportClient) const
{
	if (!ViewportClient.GetViewLocation().Equals(LastPreviewCameraLocation))
	{
		return true;
	}
	if (!ViewportClient.GetViewRotation().Equals(LastPreviewCameraRotation))
	{
		return true;
	}
	return !ViewportClient.GetLookAtLocation().Equals(LastPreviewCameraLookAt);
}

EActiveTimerReturnType SNiagaraSystemDiff::SyncPreviewCameras(double InCurrentTime, float InDeltaTime)
{
	const TSharedPtr<FEditorViewportClient> OldClient = OldPane->GetPreviewViewportClient();
	const TSharedPtr<FEditorViewportClient> NewClient = NewPane->GetPreviewViewportClient();
	if (!bPreviewEnabled || !bLinkPreviewCameras || !OldClient.IsValid() || !NewClient.IsValid())
	{
		PreviewCameraSyncTimer.Reset();
		return EActiveTimerReturnType::Stop;
	}

	// Whichever camera moved since the last sync leads; the other follows.
	const bool bOldMoved = HasPreviewCameraMoved(*OldClient);
	const bool bNewMoved = HasPreviewCameraMoved(*NewClient);
	if (!bOldMoved && !bNewMoved)
	{
		return EActiveTimerReturnType::Continue;
	}
	const TSharedPtr<FEditorViewportClient> Leader = bOldMoved ? OldClient : NewClient;
	const TSharedPtr<FEditorViewportClient> Follower = bOldMoved ? NewClient : OldClient;
	LastPreviewCameraLocation = Leader->GetViewLocation();
	LastPreviewCameraRotation = Leader->GetViewRotation();
	LastPreviewCameraLookAt = Leader->GetLookAtLocation();
	Follower->SetViewLocation(LastPreviewCameraLocation);
	Follower->SetViewRotation(LastPreviewCameraRotation);
	Follower->SetLookAtLocation(LastPreviewCameraLookAt);
	Follower->Invalidate();
	return EActiveTimerReturnType::Continue;
}

#undef LOCTEXT_NAMESPACE
