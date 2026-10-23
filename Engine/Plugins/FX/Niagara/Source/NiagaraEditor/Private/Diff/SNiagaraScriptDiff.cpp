// Copyright Epic Games, Inc. All Rights Reserved.

#include "Diff/SNiagaraScriptDiff.h"

#include "Diff/NiagaraDiffAssetLoading.h"
#include "Diff/NiagaraDiffWindowUtilities.h"
#include "Diff/NiagaraScriptDiffer.h"
#include "Diff/SNiagaraDiffTree.h"
#include "EdGraph/EdGraphPin.h"
#include "GraphEditor.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/ConfigCacheIni.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFactory.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "Styling/AppStyle.h"
#include "UObject/SoftObjectPath.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SNiagaraScriptDiff"

namespace SNiagaraScriptDiffPrivate
{
	/** One side's read-only graph, with a picker for which of the script's versions it shows. */
	class SGraphPane : public SCompoundWidget
	{
	public:
		using FVersionItem = TSharedPtr<FNiagaraAssetVersion>;

		SLATE_BEGIN_ARGS(SGraphPane) {}
			SLATE_ARGUMENT(UNiagaraScript*, Script)
			SLATE_ARGUMENT(FText, Title)
			SLATE_ARGUMENT(FGuid, Version)
			SLATE_ARGUMENT(TSharedPtr<TArray<FDiffSingleResult>>, DiffResults)
			SLATE_ATTRIBUTE(int32, FocusedDiffResult)
			SLATE_EVENT(FSimpleDelegate, OnVersionChanged)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			Script = InArgs._Script;
			DiffResults = InArgs._DiffResults;
			FocusedDiffResult = InArgs._FocusedDiffResult;
			OnVersionChanged = InArgs._OnVersionChanged;

			// A version this side doesn't have, e.g. one added since the script was saved, falls back to the exposed version.
			const FGuid ExposedVersion = Script->GetExposedVersion().VersionGuid;
			FVersionItem ExposedVersionItem;
			for (const FNiagaraAssetVersion& Version : Script->GetAllAvailableVersions())
			{
				Versions.Add(MakeShared<FNiagaraAssetVersion>(Version));
				if (Version.VersionGuid == InArgs._Version)
				{
					SelectedVersion = Versions.Last();
				}
				if (Version.VersionGuid == ExposedVersion)
				{
					ExposedVersionItem = Versions.Last();
				}
			}
			if (!SelectedVersion.IsValid())
			{
				SelectedVersion = ExposedVersionItem;
			}
			if (!SelectedVersion.IsValid() && !Versions.IsEmpty())
			{
				SelectedVersion = Versions[0];
			}

			ChildSlot
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(4.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(InArgs._Title).ToolTipText(InArgs._Title).Font(FAppStyle::GetFontStyle("BoldFont"))
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SComboBox<FVersionItem>)
						.OptionsSource(&Versions)
						.InitiallySelectedItem(SelectedVersion)
						.OnGenerateWidget(this, &SGraphPane::MakeVersionWidget)
						.OnSelectionChanged(this, &SGraphPane::OnVersionSelected)
						.IsEnabled(Versions.Num() > 1)
						.ToolTipText(LOCTEXT("VersionTooltip", "Which version of the script this side shows."))
						[
							SNew(STextBlock).Text(this, &SGraphPane::GetSelectedVersionText)
						]
					]
				]
				+ SVerticalBox::Slot().FillHeight(1.0f)
				[
					SAssignNew(GraphContainer, SBox)
				]
			];
			RebuildGraphEditor();
		}

		FGuid GetVersion() const
		{
			return SelectedVersion.IsValid() ? SelectedVersion->VersionGuid : FGuid();
		}

		/** Replaced when the version changes; null if the version has no graph. */
		TSharedPtr<SGraphEditor> GetGraphEditor() const
		{
			return GraphEditor;
		}

		UNiagaraGraph* GetGraph() const
		{
			const UNiagaraScriptSource* Source = SelectedVersion.IsValid() ? Cast<UNiagaraScriptSource>(Script->GetSource(SelectedVersion->VersionGuid)) : nullptr;
			return Source ? Source->NodeGraph : nullptr;
		}

		void JumpTo(const UEdGraphNode* Node, const UEdGraphPin* Pin)
		{
			if (!GraphEditor.IsValid())
			{
				return;
			}
			if (Pin != nullptr)
			{
				GraphEditor->JumpToPin(Pin);
			}
			else if (Node != nullptr)
			{
				GraphEditor->JumpToNode(Node, false, false);
			}
		}

	private:
		void RebuildGraphEditor()
		{
			UNiagaraGraph* Graph = GetGraph();
			if (Graph == nullptr)
			{
				GraphEditor.Reset();
				GraphContainer->SetContent(SNew(STextBlock).Text(LOCTEXT("NoGraph", "This version has no graph.")));
				return;
			}
			FGraphAppearanceInfo Appearance;
			Appearance.CornerText = LOCTEXT("CornerText", "NIAGARA");
			GraphEditor = SNew(SGraphEditor)
				.GraphToEdit(Graph)
				.IsEditable(false)
				.ShowGraphStateOverlay(false)
				.Appearance(Appearance)
				.DiffResults(DiffResults)
				.FocusedDiffResult(FocusedDiffResult);
			GraphEditor->SetNodeFactory(MakeShared<FNiagaraNodeFactory>());
			GraphContainer->SetContent(GraphEditor.ToSharedRef());
		}

		FText GetVersionText(const FNiagaraAssetVersion& Version) const
		{
			const FText VersionText = FText::FromString(UE::Niagara::Diff::GetScriptVersionText(Version));
			if (Version.VersionGuid == Script->GetExposedVersion().VersionGuid)
			{
				return FText::Format(LOCTEXT("ExposedVersionFormat", "Version {0} (exposed)"), VersionText);
			}
			return FText::Format(LOCTEXT("VersionFormat", "Version {0}"), VersionText);
		}

		FText GetSelectedVersionText() const
		{
			return SelectedVersion.IsValid() ? GetVersionText(*SelectedVersion) : FText();
		}

		TSharedRef<SWidget> MakeVersionWidget(FVersionItem Item) const
		{
			return SNew(STextBlock).Text(GetVersionText(*Item));
		}

		void OnVersionSelected(FVersionItem Item, ESelectInfo::Type SelectInfo)
		{
			if (Item.IsValid() && Item != SelectedVersion)
			{
				SelectedVersion = Item;
				RebuildGraphEditor();
				OnVersionChanged.ExecuteIfBound();
			}
		}

		TObjectPtr<UNiagaraScript> Script;
		TArray<FVersionItem> Versions;
		FVersionItem SelectedVersion;
		TSharedPtr<TArray<FDiffSingleResult>> DiffResults;
		TAttribute<int32> FocusedDiffResult;
		FSimpleDelegate OnVersionChanged;
		TSharedPtr<SBox> GraphContainer;
		TSharedPtr<SGraphEditor> GraphEditor;
	};

	UEdGraphNode* FindNode(const UNiagaraGraph* Graph, const FGuid& NodeGuid)
	{
		if (Graph == nullptr || !NodeGuid.IsValid())
		{
			return nullptr;
		}
		const TObjectPtr<UEdGraphNode>* Node = Graph->Nodes.FindByPredicate([&NodeGuid](const TObjectPtr<UEdGraphNode>& Candidate) { return Candidate != nullptr && Candidate->NodeGuid == NodeGuid; });
		return Node ? Node->Get() : nullptr;
	}

	UEdGraphPin* FindPin(const UEdGraphNode* Node, const FString& PinKey)
	{
		if (Node == nullptr)
		{
			return nullptr;
		}
		UEdGraphPin* const* Pin = Node->Pins.FindByPredicate([&PinKey](const UEdGraphPin* Candidate) { return UE::Niagara::Diff::GetGraphPinKey(*Candidate) == PinKey; });
		return Pin ? *Pin : nullptr;
	}

	constexpr const TCHAR* ConfigSection = TEXT("NiagaraScriptDiff");

	EDiffType::Category GetDiffCategory(ENiagaraDiffKind Kind)
	{
		switch (Kind)
		{
			case ENiagaraDiffKind::Added:	return EDiffType::ADDITION;
			case ENiagaraDiffKind::Removed:	return EDiffType::SUBTRACTION;
			default:						return EDiffType::MODIFICATION;
		}
	}
}

void SNiagaraScriptDiff::Construct(const FArguments& InArgs)
{
	using namespace SNiagaraScriptDiffPrivate;
	using namespace UE::Niagara::Diff;

	OldScript = InArgs._OldScript;
	NewScript = InArgs._NewScript;
	check(OldScript && NewScript);
	OldLabel = InArgs._OldLabel;
	NewLabel = InArgs._NewLabel;

	OldViewScript = MakeIsolatedCopy(*OldScript);
	NewViewScript = OldScript == NewScript ? OldViewScript.Get() : MakeIsolatedCopy(*NewScript);
	DiffResults = MakeShared<TArray<FDiffSingleResult>>();
	GConfig->GetBool(ConfigSection, TEXT("bLinkGraphViews"), bLinkGraphViews, GEditorPerProjectIni);

	// The toolbar holds the tree's buttons, so the tree is made first.
	SAssignNew(DiffTree, SNiagaraDiffTree).OnSelectionChanged(this, &SNiagaraScriptDiff::OnDiffSelectionChanged);

	const TAttribute<int32> FocusedDiffResultAttribute = TAttribute<int32>::CreateSP(this, &SNiagaraScriptDiff::GetFocusedDiffResult);
	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(4.0f)
		[
			MakeToolbar()
		]
		+ SVerticalBox::Slot().FillHeight(1.0f)
		[
			SNew(SSplitter).Orientation(Orient_Horizontal)
			+ SSplitter::Slot().Value(0.3f)
			[
				SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(2.0f)
				[
					DiffTree.ToSharedRef()
				]
			]
			+ SSplitter::Slot().Value(0.35f)
			[
				SAssignNew(OldPane, SGraphPane)
				.Script(OldViewScript)
				.Title(FText::Format(LOCTEXT("OldPaneTitle", "Old: {0}"), OldLabel))
				.Version(InArgs._OldVersion)
				.DiffResults(DiffResults)
				.FocusedDiffResult(FocusedDiffResultAttribute)
				.OnVersionChanged(this, &SNiagaraScriptDiff::RunDiff)
			]
			+ SSplitter::Slot().Value(0.35f)
			[
				SAssignNew(NewPane, SGraphPane)
				.Script(NewViewScript)
				.Title(FText::Format(LOCTEXT("NewPaneTitle", "New: {0}"), NewLabel))
				.Version(InArgs._NewVersion)
				.DiffResults(DiffResults)
				.FocusedDiffResult(FocusedDiffResultAttribute)
				.OnVersionChanged(this, &SNiagaraScriptDiff::RunDiff)
			]
		]
	];

	RunDiff();
}

void SNiagaraScriptDiff::OpenWindow(UNiagaraScript& InOldScript, UNiagaraScript& InNewScript, const FText& InOldLabel, const FText& InNewLabel, const FGuid& OldVersion, const FGuid& NewVersion)
{
	const FText WindowTitle = FText::Format(LOCTEXT("WindowTitle", "{0} - Niagara Script Diff"), InNewLabel);
	const TSharedRef<SWindow> Window = SNew(SWindow).Title(WindowTitle).ClientSize(FVector2f(1800.0f, 1000.0f));
	Window->SetContent(SNew(SNiagaraScriptDiff).OldScript(&InOldScript).NewScript(&InNewScript).OldLabel(InOldLabel).NewLabel(InNewLabel).OldVersion(OldVersion).NewVersion(NewVersion));
	UE::Niagara::Diff::ShowDiffWindow(Window);
}

void SNiagaraScriptDiff::OpenDiffWindow(UNiagaraScript& InOldScript, UNiagaraScript& InNewScript, const FRevisionInfo& OldRevision, const FRevisionInfo& NewRevision)
{
	using namespace UE::Niagara::Diff;
	const FText RevisionFormat = LOCTEXT("RevisionLabelFormat", "{0} ({1})");
	OpenWindow(InOldScript, InNewScript, FText::Format(RevisionFormat, GetAssetDisplayText(InOldScript), GetRevisionText(OldRevision)), FText::Format(RevisionFormat, GetAssetDisplayText(InNewScript), GetRevisionText(NewRevision)), FGuid(), FGuid());
}

bool SNiagaraScriptDiff::CanDiffAgainstSaved(const UNiagaraScript& Script)
{
	return UE::Niagara::Diff::CanDiffAgainstSaved(Script);
}

void SNiagaraScriptDiff::OpenDiffAgainstSaved(UNiagaraScript& Script, UNiagaraScript& WorkingScript, const FGuid& Version)
{
	UNiagaraScript* SavedScript = CanDiffAgainstSaved(Script) ? UE::Niagara::Diff::LoadScriptCopy(FSoftObjectPath(&Script)) : nullptr;
	if (SavedScript == nullptr)
	{
		return;
	}
	const FText ScriptName = FText::FromString(Script.GetName());
	OpenWindow(*SavedScript, WorkingScript, FText::Format(LOCTEXT("SavedLabelFormat", "{0} (saved)"), ScriptName), FText::Format(LOCTEXT("UnsavedLabelFormat", "{0} (unsaved changes)"), ScriptName), Version, Version);
}

void SNiagaraScriptDiff::OpenVersionDiff(UNiagaraScript& Script, const FGuid& OldVersion, const FGuid& NewVersion)
{
	const FText ScriptName = FText::FromString(Script.GetName());
	OpenWindow(Script, Script, ScriptName, ScriptName, OldVersion, NewVersion);
}

void SNiagaraScriptDiff::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(OldScript);
	Collector.AddReferencedObject(NewScript);
	Collector.AddReferencedObject(OldViewScript);
	Collector.AddReferencedObject(NewViewScript);
}

FString SNiagaraScriptDiff::GetReferencerName() const
{
	return TEXT("SNiagaraScriptDiff");
}

TSharedRef<SWidget> SNiagaraScriptDiff::MakeToolbar()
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
			.OnClicked(this, &SNiagaraScriptDiff::CopyAsText)
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12.0f, 0.0f, 0.0f, 0.0f)
		[
			DiffTree->MakeShowCosmeticToggle()
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SCheckBox)
			.IsChecked(this, &SNiagaraScriptDiff::GetLinkGraphViewsState)
			.OnCheckStateChanged(this, &SNiagaraScriptDiff::OnLinkGraphViewsChanged)
			.ToolTipText(LOCTEXT("LinkGraphViewsTooltip", "Pan and zoom both graphs together."))
			[
				SNew(STextBlock).Text(LOCTEXT("LinkGraphViews", "Link views"))
			]
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).HAlign(HAlign_Right).VAlign(VAlign_Center).Padding(0.0f, 0.0f, 4.0f, 0.0f)
		[
			SNew(STextBlock).Text(DiffTree.ToSharedRef(), &SNiagaraDiffTree::GetSummaryText)
		];
}

FString SNiagaraScriptDiff::GetSideDescription(bool bIsOldSide) const
{
	const TSharedPtr<SNiagaraScriptDiffPrivate::SGraphPane>& Pane = bIsOldSide ? OldPane : NewPane;
	const UNiagaraScript* Script = bIsOldSide ? OldViewScript : NewViewScript;
	const FNiagaraAssetVersion* Version = Script->FindVersionData(Pane->GetVersion());
	const FString Label = (bIsOldSide ? OldLabel : NewLabel).ToString();
	return Version ? FString::Printf(TEXT("%s, version %s"), *Label, *UE::Niagara::Diff::GetScriptVersionText(*Version)) : Label;
}

FReply SNiagaraScriptDiff::CopyAsText() const
{
	FPlatformApplicationMisc::ClipboardCopy(*UE::Niagara::Diff::BuildTextReport(*Root, TEXT("script"), GetSideDescription(true), GetSideDescription(false), DiffTree->IsShowingCosmetic()));
	return FReply::Handled();
}

void SNiagaraScriptDiff::RunDiff()
{
	Root = UE::Niagara::Diff::DiffScriptVersions(*OldViewScript, OldPane->GetVersion(), *NewViewScript, NewPane->GetVersion());
	DiffResults->Reset();
	DiffResultByEntry.Reset();
	FocusedDiffResult = INDEX_NONE;
	BuildDiffResults(*Root, nullptr);
	DiffTree->SetRoot(Root.ToSharedRef());
	// A version change replaces that side's graph editor, which needs locking again.
	UpdateGraphViewLock();
}

ECheckBoxState SNiagaraScriptDiff::GetLinkGraphViewsState() const
{
	return bLinkGraphViews ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraScriptDiff::OnLinkGraphViewsChanged(ECheckBoxState NewState)
{
	bLinkGraphViews = NewState == ECheckBoxState::Checked;
	GConfig->SetBool(SNiagaraScriptDiffPrivate::ConfigSection, TEXT("bLinkGraphViews"), bLinkGraphViews, GEditorPerProjectIni);
	UpdateGraphViewLock();
}

void SNiagaraScriptDiff::UpdateGraphViewLock()
{
	const TSharedPtr<SGraphEditor> OldGraphEditor = OldPane->GetGraphEditor();
	const TSharedPtr<SGraphEditor> NewGraphEditor = NewPane->GetGraphEditor();
	if (!OldGraphEditor.IsValid() || !NewGraphEditor.IsValid())
	{
		return;
	}
	if (bLinkGraphViews)
	{
		OldGraphEditor->LockToGraphEditor(NewGraphEditor);
		NewGraphEditor->LockToGraphEditor(OldGraphEditor);
	}
	else
	{
		OldGraphEditor->UnlockFromGraphEditor(NewGraphEditor);
		NewGraphEditor->UnlockFromGraphEditor(OldGraphEditor);
	}
}

void SNiagaraScriptDiff::BuildDiffResults(const FNiagaraDiffEntry& Entry, const FNiagaraDiffEntry* NodeEntry)
{
	using namespace SNiagaraScriptDiffPrivate;

	if (Entry.Category == ENiagaraDiffCategory::GraphNode && (Entry.Locator.OldGraphNodeGuid.IsValid() || Entry.Locator.NewGraphNodeGuid.IsValid()))
	{
		NodeEntry = &Entry;
	}

	// Cosmetic changes such as node moves aren't highlighted.
	if (NodeEntry != nullptr && !Entry.bCosmetic && Entry.CountDifferences(false) > 0)
	{
		UEdGraphNode* OldNode = FindNode(OldPane->GetGraph(), NodeEntry->Locator.OldGraphNodeGuid);
		UEdGraphNode* NewNode = FindNode(NewPane->GetGraph(), NodeEntry->Locator.NewGraphNodeGuid);
		FDiffSingleResult Result;
		if (&Entry == NodeEntry)
		{
			// Pins get their own highlights, so the node is only highlighted for changes to the node itself.
			const bool bNodeChanged = Entry.Kind != ENiagaraDiffKind::Container || Entry.Children.ContainsByPredicate([](const TSharedRef<FNiagaraDiffEntry>& Child) { return Child->Category != ENiagaraDiffCategory::GraphPin && Child->CountDifferences(false) > 0; });
			if (bNodeChanged)
			{
				Result.Node1 = OldNode;
				Result.Node2 = NewNode;
				Result.Diff = Entry.Kind == ENiagaraDiffKind::Added ? EDiffType::NODE_ADDED : Entry.Kind == ENiagaraDiffKind::Removed ? EDiffType::NODE_REMOVED : EDiffType::NODE_PROPERTY;
			}
		}
		else if (Entry.Category == ENiagaraDiffCategory::GraphPin)
		{
			Result.Pin1 = Entry.Kind == ENiagaraDiffKind::Added ? nullptr : FindPin(OldNode, Entry.Locator.OldGraphPinKey);
			Result.Pin2 = Entry.Kind == ENiagaraDiffKind::Removed ? nullptr : FindPin(NewNode, Entry.Locator.NewGraphPinKey);
			Result.Node1 = Result.Pin1 ? OldNode : nullptr;
			Result.Node2 = Result.Pin2 ? NewNode : nullptr;
			Result.Diff = Entry.Kind == ENiagaraDiffKind::Container ? EDiffType::PIN_DEFAULT_VALUE : EDiffType::NODE_PIN_COUNT;
		}
		if (Result.Node1 != nullptr || Result.Node2 != nullptr)
		{
			Result.Category = GetDiffCategory(Entry.Kind);
			Result.DisplayString = Entry.Label;
			DiffResultByEntry.Add(&Entry, DiffResults->Add(Result));
		}
	}

	for (const TSharedRef<FNiagaraDiffEntry>& Child : Entry.Children)
	{
		BuildDiffResults(*Child, NodeEntry);
	}
}

void SNiagaraScriptDiff::OnDiffSelectionChanged(TConstArrayView<const FNiagaraDiffEntry*> Chain)
{
	FocusedDiffResult = INDEX_NONE;
	for (int32 ChainIndex = Chain.Num() - 1; ChainIndex >= 0 && FocusedDiffResult == INDEX_NONE; --ChainIndex)
	{
		FocusedDiffResult = DiffResultByEntry.FindRef(Chain[ChainIndex], INDEX_NONE);
	}
	if (FocusedDiffResult == INDEX_NONE)
	{
		return;
	}
	const FDiffSingleResult& Result = (*DiffResults)[FocusedDiffResult];
	OldPane->JumpTo(Result.Node1, Result.Pin1);
	NewPane->JumpTo(Result.Node2, Result.Pin2);
}

#undef LOCTEXT_NAMESPACE
