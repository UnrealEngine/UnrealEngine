// Copyright Epic Games, Inc. All Rights Reserved.

#include "Diff/SNiagaraSystemDiff.h"

#include "AssetRegistry/PackageReader.h"
#include "Diff/NiagaraDiffAssetLoading.h"
#include "Diff/NiagaraDiffWindowUtilities.h"
#include "Diff/NiagaraSystemDiffer.h"
#include "Diff/SNiagaraDiffTree.h"
#include "Diff/SNiagaraScriptDiff.h"
#include "Diff/SNiagaraSystemDiffStackPane.h"
#include "EditorViewportClient.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraScratchPadContainer.h"
#include "NiagaraScript.h"
#include "NiagaraSystem.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "UObject/ObjectResource.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SNiagaraSystemDiff"

namespace SNiagaraSystemDiffPrivate
{
	constexpr const TCHAR* ConfigSection = TEXT("NiagaraSystemDiff");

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

	OldViewSystem = MakeIsolatedCopy(*OldSystem);
	NewViewSystem = MakeIsolatedCopy(*NewSystem);

	GConfig->GetBool(ConfigSection, TEXT("bPreviewEnabled"), bPreviewEnabled, GEditorPerProjectIni);
	GConfig->GetBool(ConfigSection, TEXT("bLinkPreviewCameras"), bLinkPreviewCameras, GEditorPerProjectIni);
	GConfig->GetBool(ConfigSection, TEXT("bIsolatePreviewSelection"), bIsolatePreviewSelection, GEditorPerProjectIni);
	// The toolbar holds the tree's and graphs' toggles, so both are made first.
	SAssignNew(DiffTree, SNiagaraDiffTree).OnSelectionChanged(this, &SNiagaraSystemDiff::OnDiffSelectionChanged);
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
						SAssignNew(OldPane, SNiagaraSystemDiffStackPane)
						.System(OldViewSystem)
						.Title(FText::Format(LOCTEXT("OldPaneTitle", "Old: {0}"), FText::FromString(OldDescription)))
						.TitleToolTip(InArgs._OldLabel.IsEmpty() ? FText::FromString(OldSystem->GetPathName()) : InArgs._OldLabel)
					]
					+ SSplitter::Slot().Value(0.5f)
					[
						SAssignNew(NewPane, SNiagaraSystemDiffStackPane)
						.System(NewViewSystem)
						.Title(FText::Format(LOCTEXT("NewPaneTitle", "New: {0}"), FText::FromString(NewDescription)))
						.TitleToolTip(InArgs._NewLabel.IsEmpty() ? FText::FromString(NewSystem->GetPathName()) : InArgs._NewLabel)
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

void SNiagaraSystemDiff::OnDiffSelectionChanged(TConstArrayView<const FNiagaraDiffEntry*> Chain)
{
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
