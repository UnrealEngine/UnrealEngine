// Copyright Epic Games, Inc. All Rights Reserved.

#include "Diff/SNiagaraSystemDiff.h"

#include "AssetRegistry/PackageReader.h"
#include "Diff/NiagaraDiffAssetLoading.h"
#include "Diff/NiagaraSystemDiffer.h"
#include "Diff/SNiagaraSystemDiffStackPane.h"
#include "EditorViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "Misc/Paths.h"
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
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SExpanderArrow.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SNiagaraSystemDiff"

namespace SNiagaraSystemDiffPrivate
{
	const FName ColumnChange("Change");
	const FName ColumnOld("Old");
	const FName ColumnNew("New");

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

	FSlateColor GetKindColor(const FNiagaraDiffEntry& Entry)
	{
		if (Entry.bCosmetic)
		{
			return FSlateColor::UseSubduedForeground();
		}
		switch (Entry.Kind)
		{
			case ENiagaraDiffKind::Added:	return FLinearColor(0.35f, 0.8f, 0.35f);
			case ENiagaraDiffKind::Removed:	return FLinearColor(0.9f, 0.35f, 0.3f);
			case ENiagaraDiffKind::Changed:	return FLinearColor(0.95f, 0.75f, 0.3f);
			case ENiagaraDiffKind::Moved:	return FLinearColor(0.4f, 0.7f, 1.0f);
			default:						return FSlateColor::UseForeground();
		}
	}

	FText GetKindText(ENiagaraDiffKind Kind)
	{
		switch (Kind)
		{
			case ENiagaraDiffKind::Added:	return LOCTEXT("KindAdded", "Added");
			case ENiagaraDiffKind::Removed:	return LOCTEXT("KindRemoved", "Removed");
			case ENiagaraDiffKind::Changed:	return LOCTEXT("KindChanged", "Changed");
			case ENiagaraDiffKind::Moved:	return LOCTEXT("KindMoved", "Moved");
			default:						return FText();
		}
	}

	FText GetRevisionText(const FRevisionInfo& Revision)
	{
		if (Revision.Changelist != INDEX_NONE)
		{
			return FText::Format(LOCTEXT("ChangelistRevision", "CL {0}"), Revision.Changelist);
		}
		if (Revision.Revision.EndsWith(FPackageName::GetAssetPackageExtension()))
		{
			return FText::FromString(Revision.Revision);
		}
		if (!Revision.Revision.IsEmpty())
		{
			return FText::Format(LOCTEXT("NamedRevision", "Revision {0}"), FText::FromString(Revision.Revision));
		}
		return LOCTEXT("LocalRevision", "Local");
	}

	/** Revisions and external files load into temp packages whose paths mean nothing to the user. */
	FText GetSystemText(const UNiagaraSystem& System)
	{
		const bool bIsTemp = FPackageName::IsTempPackage(System.GetPackage()->GetName());
		return FText::FromString(bIsTemp ? System.GetName() : System.GetPathName());
	}

	class SDiffEntryRow : public SMultiColumnTableRow<TSharedRef<FNiagaraDiffEntry>>
	{
	public:
		SLATE_BEGIN_ARGS(SDiffEntryRow) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable, const TSharedRef<FNiagaraDiffEntry>& InEntry)
		{
			Entry = InEntry;
			SMultiColumnTableRow::Construct(FSuperRowType::FArguments(), OwnerTable);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
		{
			if (ColumnName == ColumnChange)
			{
				return SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SExpanderArrow, SharedThis(this))
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
					[
						SNew(STextBlock).Text(GetKindText(Entry->Kind)).ColorAndOpacity(GetKindColor(*Entry))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(Entry->Label).ToolTipText(Entry->Label)
					];
			}

			const bool bIsOld = ColumnName == ColumnOld;
			const FText& Value = bIsOld ? Entry->OldValue : Entry->NewValue;
			return SNew(STextBlock).Text(Value).ToolTipText(Value).ColorAndOpacity(bIsOld ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground());
		}

	private:
		TSharedPtr<FNiagaraDiffEntry> Entry;
	};

	/** Assets the user can open elsewhere are duplicated into a temp package; revisions and files already live in one. */
	UNiagaraSystem* MakeIsolatedCopy(UNiagaraSystem& System)
	{
		if (FPackageName::IsTempPackage(System.GetPackage()->GetName()))
		{
			return &System;
		}
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraDiff/%s_%s"), *System.GetName(), *FGuid::NewGuid().ToString()));
		// Not standalone, so the copy is collected once the window releases it.
		return CastChecked<UNiagaraSystem>(StaticDuplicateObject(&System, Package, System.GetFName(), RF_AllFlags & ~RF_Standalone));
	}

	void BuildParentMap(const TSharedRef<FNiagaraDiffEntry>& Entry, TMap<const FNiagaraDiffEntry*, TSharedPtr<FNiagaraDiffEntry>>& OutParentByEntry)
	{
		for (const TSharedRef<FNiagaraDiffEntry>& Child : Entry->Children)
		{
			OutParentByEntry.Add(&Child.Get(), Entry);
			BuildParentMap(Child, OutParentByEntry);
		}
	}
}

void SNiagaraSystemDiff::Construct(const FArguments& InArgs)
{
	using namespace SNiagaraSystemDiffPrivate;

	OldSystem = InArgs._OldSystem;
	NewSystem = InArgs._NewSystem;
	check(OldSystem && NewSystem);

	Root = UE::Niagara::Diff::DiffSystems(*OldSystem, *NewSystem);
	BuildParentMap(Root.ToSharedRef(), ParentByEntry);
	NumDifferences = Root->CountDifferences(false);
	NumCosmeticDifferences = Root->CountDifferences(true) - NumDifferences;
	OldDescription = FText::Format(LOCTEXT("DescriptionFormat", "{0} ({1})"), GetSystemText(*OldSystem), GetRevisionText(InArgs._OldRevision)).ToString();
	NewDescription = FText::Format(LOCTEXT("DescriptionFormat", "{0} ({1})"), GetSystemText(*NewSystem), GetRevisionText(InArgs._NewRevision)).ToString();

	OldViewSystem = MakeIsolatedCopy(*OldSystem);
	NewViewSystem = MakeIsolatedCopy(*NewSystem);

	GConfig->GetBool(ConfigSection, TEXT("bPreviewEnabled"), bPreviewEnabled, GEditorPerProjectIni);
	GConfig->GetBool(ConfigSection, TEXT("bLinkPreviewCameras"), bLinkPreviewCameras, GEditorPerProjectIni);
	GConfig->GetBool(ConfigSection, TEXT("bIsolatePreviewSelection"), bIsolatePreviewSelection, GEditorPerProjectIni);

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
					SNew(SOverlay)
					+ SOverlay::Slot()
					[
						SAssignNew(TreeView, STreeView<FEntryRef>)
						.TreeItemsSource(&RootItems)
						.OnGenerateRow(this, &SNiagaraSystemDiff::GenerateRow)
						.OnGetChildren(this, &SNiagaraSystemDiff::GetEntryChildren)
						.OnSelectionChanged(this, &SNiagaraSystemDiff::OnTreeSelectionChanged)
						.SelectionMode(ESelectionMode::Single)
						.HeaderRow
						(
							SNew(SHeaderRow)
							+ SHeaderRow::Column(ColumnChange).DefaultLabel(LOCTEXT("ChangeColumn", "Change")).FillWidth(0.5f)
							+ SHeaderRow::Column(ColumnOld).DefaultLabel(LOCTEXT("OldColumn", "Old")).FillWidth(0.25f)
							+ SHeaderRow::Column(ColumnNew).DefaultLabel(LOCTEXT("NewColumn", "New")).FillWidth(0.25f)
						)
					]
					+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text_Lambda([this]() { return NumCosmeticDifferences > 0 ? LOCTEXT("OnlyCosmeticDifferences", "Only cosmetic differences, which are hidden") : LOCTEXT("NoDifferences", "No differences detected"); })
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						.Visibility_Lambda([this]() { return RootItems.IsEmpty() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
					]
				]
			]
			+ SSplitter::Slot().Value(0.3f)
			[
				SAssignNew(OldPane, SNiagaraSystemDiffStackPane)
				.System(OldViewSystem)
				.Title(FText::Format(LOCTEXT("OldPaneTitle", "Old: {0}"), FText::FromString(OldDescription)))
				.TitleToolTip(FText::FromString(OldSystem->GetPathName()))
			]
			+ SSplitter::Slot().Value(0.3f)
			[
				SAssignNew(NewPane, SNiagaraSystemDiffStackPane)
				.System(NewViewSystem)
				.Title(FText::Format(LOCTEXT("NewPaneTitle", "New: {0}"), FText::FromString(NewDescription)))
				.TitleToolTip(FText::FromString(NewSystem->GetPathName()))
			]
		]
	];

	OldPane->MarkChanges(*Root, true);
	NewPane->MarkChanges(*Root, false);
	OldPane->SetPreviewIsolatesFocus(bIsolatePreviewSelection);
	NewPane->SetPreviewIsolatesFocus(bIsolatePreviewSelection);
	RefreshTree();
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

	const TSharedPtr<SWindow> ActiveModal = FSlateApplication::Get().GetActiveModalWindow();
	if (ActiveModal.IsValid())
	{
		FSlateApplication::Get().AddWindowAsNativeChild(Window, ActiveModal.ToSharedRef());
	}
	else
	{
		FSlateApplication::Get().AddWindow(Window);
	}
}

bool SNiagaraSystemDiff::CanDiffAgainstSaved(const UNiagaraSystem& System)
{
	const FString PackageName = System.GetPackage()->GetName();
	return !FPackageName::IsTempPackage(PackageName) && FPackageName::DoesPackageExist(PackageName);
}

void SNiagaraSystemDiff::OpenDiffAgainstSaved(UNiagaraSystem& System)
{
	UNiagaraSystem* SavedSystem = CanDiffAgainstSaved(System) ? UE::Niagara::Diff::LoadSystemCopy(FSoftObjectPath(&System)) : nullptr;
	if (SavedSystem == nullptr)
	{
		return;
	}
	FRevisionInfo SavedRevision = FRevisionInfo::InvalidRevision();
	SavedRevision.Revision = FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(System.GetPackage()->GetName(), FPackageName::GetAssetPackageExtension()));
	OpenDiffWindow(*SavedSystem, System, SavedRevision, FRevisionInfo::InvalidRevision());
}

void SNiagaraSystemDiff::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(OldSystem);
	Collector.AddReferencedObject(NewSystem);
	Collector.AddReferencedObject(OldViewSystem);
	Collector.AddReferencedObject(NewViewSystem);
}

void SNiagaraSystemDiff::OnTreeSelectionChanged(TSharedPtr<FNiagaraDiffEntry> SelectedEntry, ESelectInfo::Type SelectInfo)
{
	TArray<const FNiagaraDiffEntry*> Chain;
	for (const FNiagaraDiffEntry* Current = SelectedEntry.Get(); Current != nullptr && Current != Root.Get(); Current = ParentByEntry.FindRef(Current).Get())
	{
		Chain.Insert(Current, 0);
	}

	const FNiagaraDiffStackFocus Focus = UE::Niagara::Diff::MakeStackFocus(Chain);
	OldPane->Focus(Focus);
	NewPane->Focus(Focus);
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
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ToolTipText(LOCTEXT("PreviousDifference", "Previous difference"))
			.OnClicked(this, &SNiagaraSystemDiff::SelectAdjacentDifference, -1)
			[
				SNew(SImage).Image(FAppStyle::GetBrush("BlueprintDif.PrevDiff")).ColorAndOpacity(FSlateColor::UseForeground())
			]
		]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ToolTipText(LOCTEXT("NextDifference", "Next difference"))
			.OnClicked(this, &SNiagaraSystemDiff::SelectAdjacentDifference, 1)
			[
				SNew(SImage).Image(FAppStyle::GetBrush("BlueprintDif.NextDiff")).ColorAndOpacity(FSlateColor::UseForeground())
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(8.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SButton).Text(LOCTEXT("ExpandAll", "Expand All")).OnClicked(this, &SNiagaraSystemDiff::SetAllExpansion, true)
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(4.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SButton).Text(LOCTEXT("CollapseAll", "Collapse All")).OnClicked(this, &SNiagaraSystemDiff::SetAllExpansion, false)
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
			SNew(SCheckBox)
			.IsChecked(this, &SNiagaraSystemDiff::GetShowCosmeticState)
			.OnCheckStateChanged(this, &SNiagaraSystemDiff::OnShowCosmeticChanged)
			.ToolTipText(LOCTEXT("ShowCosmeticTooltip", "Show changes that don't affect the simulated or rendered result, such as parent emitter versions."))
			[
				SNew(STextBlock).Text(LOCTEXT("ShowCosmetic", "Show cosmetic changes"))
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
			SNew(STextBlock).Text(this, &SNiagaraSystemDiff::GetSummaryText)
		];
}

FReply SNiagaraSystemDiff::CopyAsText() const
{
	FPlatformApplicationMisc::ClipboardCopy(*UE::Niagara::Diff::BuildTextReport(*Root, OldDescription, NewDescription, bShowCosmetic));
	return FReply::Handled();
}

TSharedRef<ITableRow> SNiagaraSystemDiff::GenerateRow(FEntryRef Entry, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(SNiagaraSystemDiffPrivate::SDiffEntryRow, OwnerTable, Entry);
}

void SNiagaraSystemDiff::GetEntryChildren(FEntryRef Entry, TArray<FEntryRef>& OutChildren) const
{
	for (const FEntryRef& Child : Entry->Children)
	{
		if (IsEntryVisible(*Child))
		{
			OutChildren.Add(Child);
		}
	}
}

bool SNiagaraSystemDiff::IsEntryVisible(const FNiagaraDiffEntry& Entry) const
{
	return Entry.CountDifferences(bShowCosmetic) > 0;
}

void SNiagaraSystemDiff::RefreshTree()
{
	RootItems.Reset();
	GetEntryChildren(Root.ToSharedRef(), RootItems);
	TreeView->RequestTreeRefresh();
	for (const FEntryRef& Item : RootItems)
	{
		SetExpansionRecursive(Item, true);
	}
}

FReply SNiagaraSystemDiff::SetAllExpansion(bool bExpanded)
{
	for (const FEntryRef& Item : RootItems)
	{
		SetExpansionRecursive(Item, bExpanded);
	}
	return FReply::Handled();
}

void SNiagaraSystemDiff::SetExpansionRecursive(const FEntryRef& Entry, bool bExpanded)
{
	TreeView->SetItemExpansion(Entry, bExpanded);
	for (const FEntryRef& Child : Entry->Children)
	{
		SetExpansionRecursive(Child, bExpanded);
	}
}

void SNiagaraSystemDiff::GatherVisibleEntries(const FEntryRef& Entry, TArray<FEntryRef>& OutEntries) const
{
	if (!IsEntryVisible(*Entry))
	{
		return;
	}
	OutEntries.Add(Entry);
	for (const FEntryRef& Child : Entry->Children)
	{
		GatherVisibleEntries(Child, OutEntries);
	}
}

FReply SNiagaraSystemDiff::SelectAdjacentDifference(int32 Direction)
{
	TArray<FEntryRef> Entries;
	for (const FEntryRef& Item : RootItems)
	{
		GatherVisibleEntries(Item, Entries);
	}
	if (Entries.IsEmpty())
	{
		return FReply::Handled();
	}

	// Walking tree order from the selection lets a selected container step to the differences beneath it.
	const TArray<FEntryRef> SelectedItems = TreeView->GetSelectedItems();
	const int32 SelectedIndex = SelectedItems.IsEmpty() ? INDEX_NONE : Entries.IndexOfByKey(SelectedItems[0]);
	const int32 StartIndex = SelectedIndex != INDEX_NONE ? SelectedIndex : (Direction > 0 ? -1 : Entries.Num());
	int32 NewIndex = INDEX_NONE;
	for (int32 Step = 1; Step <= Entries.Num(); ++Step)
	{
		const int32 CandidateIndex = (StartIndex + Step * Direction + 2 * Entries.Num()) % Entries.Num();
		if (Entries[CandidateIndex]->Kind != ENiagaraDiffKind::Container)
		{
			NewIndex = CandidateIndex;
			break;
		}
	}
	if (NewIndex == INDEX_NONE)
	{
		return FReply::Handled();
	}

	const FEntryRef& Target = Entries[NewIndex];
	for (TSharedPtr<FNiagaraDiffEntry> Parent = ParentByEntry.FindRef(&Target.Get()); Parent.IsValid() && Parent != Root; Parent = ParentByEntry.FindRef(Parent.Get()))
	{
		TreeView->SetItemExpansion(Parent.ToSharedRef(), true);
	}
	TreeView->SetSelection(Target);
	TreeView->RequestScrollIntoView(Target);
	return FReply::Handled();
}

FText SNiagaraSystemDiff::GetSummaryText() const
{
	if (NumCosmeticDifferences > 0 && !bShowCosmetic)
	{
		return FText::Format(LOCTEXT("SummaryWithHiddenFormat", "{0} difference(s), {1} cosmetic hidden"), NumDifferences, NumCosmeticDifferences);
	}
	return FText::Format(LOCTEXT("SummaryFormat", "{0} difference(s)"), NumDifferences + (bShowCosmetic ? NumCosmeticDifferences : 0));
}

ECheckBoxState SNiagaraSystemDiff::GetShowCosmeticState() const
{
	return bShowCosmetic ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraSystemDiff::OnShowCosmeticChanged(ECheckBoxState NewState)
{
	bShowCosmetic = NewState == ECheckBoxState::Checked;
	RefreshTree();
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
