// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diff/SNiagaraScriptDiff.h"

#include "Diff/NiagaraDiffAssetLoading.h"
#include "Diff/NiagaraDiffUtilities.h"
#include "Diff/NiagaraDiffWindowUtilities.h"
#include "Diff/NiagaraScriptDiffer.h"
#include "Diff/SNiagaraDiffTree.h"
#include "Diff/SNiagaraDiffVersionPicker.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphNode_Comment.h"
#include "GraphEditor.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/ConfigCacheIni.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFactory.h"
#include "NiagaraNodeParameterMapGet.h"
#include "NiagaraNodeParameterMapSet.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraScriptVariable.h"
#include "Styling/AppStyle.h"
#include "UObject/SoftObjectPath.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SNiagaraScriptDiff"

namespace SNiagaraScriptDiffPrivate
{
	/** One side's read-only graph, with a picker for which of the script's versions it shows; a null script means this side doesn't have it. */
	class SGraphPane : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SGraphPane)
			: _AllowVersionChange(true)
		{}
			SLATE_ARGUMENT(UNiagaraScript*, Script)
			SLATE_ARGUMENT(FText, Title)
			SLATE_ARGUMENT(FGuid, Version)
			SLATE_ARGUMENT(bool, AllowVersionChange)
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

			if (Script == nullptr)
			{
				ChildSlot
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(4.0f)
					[
						SNew(STextBlock).Text(InArgs._Title).ToolTipText(InArgs._Title).Font(FAppStyle::GetFontStyle("BoldFont"))
					]
					+ SVerticalBox::Slot().FillHeight(1.0f).HAlign(HAlign_Center).VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(LOCTEXT("NoScript", "Not in this revision."))
					]
				];
				return;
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
						SAssignNew(VersionPicker, SNiagaraDiffVersionPicker)
						.IsEnabled(InArgs._AllowVersionChange)
						.Versions(Script->GetAllAvailableVersions())
						.ExposedVersion(Script->GetExposedVersion().VersionGuid)
						.InitialVersion(InArgs._Version)
						.OnVersionPicked(this, &SGraphPane::OnVersionPicked)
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
			return VersionPicker.IsValid() ? VersionPicker->GetVersion() : FGuid();
		}

		/** Replaced when the version changes; null if the version has no graph. */
		TSharedPtr<SGraphEditor> GetGraphEditor() const
		{
			return GraphEditor;
		}

		UNiagaraGraph* GetGraph() const
		{
			const FGuid Version = GetVersion();
			const UNiagaraScriptSource* Source = Script != nullptr && Version.IsValid() ? Cast<UNiagaraScriptSource>(Script->GetSource(Version)) : nullptr;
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

		void OnVersionPicked(const FGuid& Version)
		{
			RebuildGraphEditor();
			OnVersionChanged.ExecuteIfBound();
		}

		TObjectPtr<UNiagaraScript> Script;
		TSharedPtr<SNiagaraDiffVersionPicker> VersionPicker;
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

	/** By id, then by name since parameters matched by name have a different id on each side. */
	const UNiagaraScriptVariable* FindScriptVariable(const UNiagaraGraph* Graph, const FGuid& VariableGuid, FName VariableName)
	{
		if (Graph == nullptr)
		{
			return nullptr;
		}
		const UNiagaraScriptVariable* FoundByName = nullptr;
		for (const TPair<FNiagaraVariable, TObjectPtr<UNiagaraScriptVariable>>& Pair : Graph->GetAllMetaData())
		{
			if (Pair.Value != nullptr && Pair.Value->Metadata.GetVariableGuid() == VariableGuid)
			{
				return Pair.Value;
			}
			if (Pair.Value != nullptr && Pair.Value->Variable.GetName() == VariableName)
			{
				FoundByName = Pair.Value;
			}
		}
		return FoundByName;
	}

	/** The Map Get outputs and Map Set inputs that read or write the parameter, in node order. */
	TArray<UEdGraphPin*> FindParameterMapPins(const UNiagaraGraph* Graph, FName ParameterName)
	{
		TArray<UEdGraphPin*> Pins;
		if (Graph == nullptr)
		{
			return Pins;
		}
		TArray<UEdGraphNode*> Nodes(Graph->Nodes);
		Nodes.RemoveAll([](const UEdGraphNode* Node) { return Node == nullptr; });
		Nodes.Sort([](const UEdGraphNode& A, const UEdGraphNode& B) { return A.NodeGuid < B.NodeGuid; });
		for (UEdGraphNode* Node : Nodes)
		{
			const bool bIsGet = Node->IsA<UNiagaraNodeParameterMapGet>();
			if (!bIsGet && !Node->IsA<UNiagaraNodeParameterMapSet>())
			{
				continue;
			}
			const EEdGraphPinDirection ParameterDirection = bIsGet ? EGPD_Output : EGPD_Input;
			for (UEdGraphPin* Pin : Node->Pins)
			{
				if (Pin->Direction == ParameterDirection && !Pin->bHidden && Pin->PinName == ParameterName)
				{
					Pins.Add(Pin);
				}
			}
		}
		return Pins;
	}

	/** Every node of a script only one side has, for highlighting it all as added or removed. */
	void AddWholeGraphResults(const UNiagaraGraph* Graph, bool bIsOldSide, TArray<FDiffSingleResult>& OutResults)
	{
		if (Graph == nullptr)
		{
			return;
		}
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (Node == nullptr || Node->IsA<UEdGraphNode_Comment>())
			{
				continue;
			}
			FDiffSingleResult Result;
			Result.Node1 = bIsOldSide ? Node : nullptr;
			Result.Node2 = bIsOldSide ? nullptr : Node;
			Result.Diff = bIsOldSide ? EDiffType::NODE_REMOVED : EDiffType::NODE_ADDED;
			Result.Category = bIsOldSide ? EDiffType::SUBTRACTION : EDiffType::ADDITION;
			Result.DisplayString = Node->GetNodeTitle(ENodeTitleType::ListView);
			OutResults.Add(Result);
		}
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

void SNiagaraScriptDiffGraphs::Construct(const FArguments& InArgs)
{
	OnVersionChanged = InArgs._OnVersionChanged;
	bAllowVersionChange = InArgs._AllowVersionChange;
	DiffResults = MakeShared<TArray<FDiffSingleResult>>();
	GConfig->GetBool(SNiagaraScriptDiffPrivate::ConfigSection, TEXT("bLinkGraphViews"), bLinkGraphViews, GEditorPerProjectIni);
}

void SNiagaraScriptDiffGraphs::SetScripts(UNiagaraScript* OldScript, UNiagaraScript* NewScript, const FText& OldTitle, const FText& NewTitle, const FGuid& OldVersion, const FGuid& NewVersion)
{
	using namespace SNiagaraScriptDiffPrivate;

	DiffResults->Reset();
	DiffResultByEntry.Reset();
	FocusedDiffResult = INDEX_NONE;

	const TAttribute<int32> FocusedDiffResultAttribute = TAttribute<int32>::CreateSP(this, &SNiagaraScriptDiffGraphs::GetFocusedDiffResult);
	ChildSlot
	[
		SNew(SSplitter).Orientation(Orient_Horizontal)
		+ SSplitter::Slot().Value(0.5f)
		[
			SAssignNew(OldPane, SGraphPane)
			.Script(OldScript)
			.Title(FText::Format(LOCTEXT("OldPaneTitle", "Old: {0}"), OldTitle))
			.Version(OldVersion)
			.AllowVersionChange(bAllowVersionChange)
			.DiffResults(DiffResults)
			.FocusedDiffResult(FocusedDiffResultAttribute)
			.OnVersionChanged(OnVersionChanged)
		]
		+ SSplitter::Slot().Value(0.5f)
		[
			SAssignNew(NewPane, SGraphPane)
			.Script(NewScript)
			.Title(FText::Format(LOCTEXT("NewPaneTitle", "New: {0}"), NewTitle))
			.Version(NewVersion)
			.AllowVersionChange(bAllowVersionChange)
			.DiffResults(DiffResults)
			.FocusedDiffResult(FocusedDiffResultAttribute)
			.OnVersionChanged(OnVersionChanged)
		]
	];
	UpdateGraphViewLock();
}

FGuid SNiagaraScriptDiffGraphs::GetOldVersion() const
{
	return OldPane.IsValid() ? OldPane->GetVersion() : FGuid();
}

FGuid SNiagaraScriptDiffGraphs::GetNewVersion() const
{
	return NewPane.IsValid() ? NewPane->GetVersion() : FGuid();
}

void SNiagaraScriptDiffGraphs::SetDiff(const FNiagaraDiffEntry& Root)
{
	DiffResults->Reset();
	DiffResultByEntry.Reset();
	FocusedDiffResult = INDEX_NONE;
	if (OldPane.IsValid() && NewPane.IsValid())
	{
		BuildDiffResults(Root, nullptr);
	}
	// A version change replaces that side's graph editor, which needs locking again.
	UpdateGraphViewLock();
}

void SNiagaraScriptDiffGraphs::SetWholeScriptDiff()
{
	DiffResults->Reset();
	DiffResultByEntry.Reset();
	FocusedDiffResult = INDEX_NONE;
	SNiagaraScriptDiffPrivate::AddWholeGraphResults(OldPane.IsValid() ? OldPane->GetGraph() : nullptr, true, *DiffResults);
	SNiagaraScriptDiffPrivate::AddWholeGraphResults(NewPane.IsValid() ? NewPane->GetGraph() : nullptr, false, *DiffResults);
}

TSharedRef<SWidget> SNiagaraScriptDiffGraphs::MakeLinkViewsToggle()
{
	return SNew(SCheckBox)
		.IsChecked(this, &SNiagaraScriptDiffGraphs::GetLinkGraphViewsState)
		.OnCheckStateChanged(this, &SNiagaraScriptDiffGraphs::OnLinkGraphViewsChanged)
		.ToolTipText(LOCTEXT("LinkGraphViewsTooltip", "Pan and zoom both graphs together."))
		[
			SNew(STextBlock).Text(LOCTEXT("LinkGraphViews", "Link views"))
		];
}

void SNiagaraScriptDiff::Construct(const FArguments& InArgs)
{
	using namespace UE::Niagara::Diff;

	OldScript = InArgs._OldScript;
	NewScript = InArgs._NewScript;
	check(OldScript && NewScript);
	OldLabel = InArgs._OldLabel;
	NewLabel = InArgs._NewLabel;

	OldViewScript = MakeIsolatedCopy(*OldScript);
	NewViewScript = OldScript == NewScript ? OldViewScript.Get() : MakeIsolatedCopy(*NewScript);

	// The toolbar holds the tree's and graphs' toggles, so both are made first.
	SAssignNew(DiffTree, SNiagaraDiffTree).OnSelectionChanged(this, &SNiagaraScriptDiff::OnDiffSelectionChanged);
	SAssignNew(Graphs, SNiagaraScriptDiffGraphs).OnVersionChanged(this, &SNiagaraScriptDiff::RunDiff);
	Graphs->SetScripts(OldViewScript, NewViewScript, OldLabel, NewLabel, InArgs._OldVersion, InArgs._NewVersion);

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
			+ SSplitter::Slot().Value(0.7f)
			[
				Graphs.ToSharedRef()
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
			Graphs->MakeLinkViewsToggle()
		]
		+ SHorizontalBox::Slot().FillWidth(1.0f).HAlign(HAlign_Right).VAlign(VAlign_Center).Padding(0.0f, 0.0f, 4.0f, 0.0f)
		[
			SNew(STextBlock).Text(DiffTree.ToSharedRef(), &SNiagaraDiffTree::GetSummaryText)
		];
}

FString SNiagaraScriptDiff::GetSideDescription(bool bIsOldSide) const
{
	const UNiagaraScript* Script = bIsOldSide ? OldViewScript : NewViewScript;
	const FNiagaraAssetVersion* Version = Script->FindVersionData(bIsOldSide ? Graphs->GetOldVersion() : Graphs->GetNewVersion());
	const FString Label = (bIsOldSide ? OldLabel : NewLabel).ToString();
	return Version ? FString::Printf(TEXT("%s, version %s"), *Label, *UE::Niagara::Diff::GetAssetVersionText(*Version)) : Label;
}

FReply SNiagaraScriptDiff::CopyAsText() const
{
	FPlatformApplicationMisc::ClipboardCopy(*UE::Niagara::Diff::BuildTextReport(*Root, TEXT("script"), GetSideDescription(true), GetSideDescription(false), DiffTree->IsShowingCosmetic()));
	return FReply::Handled();
}

void SNiagaraScriptDiff::RunDiff()
{
	Root = UE::Niagara::Diff::DiffScriptVersions(*OldViewScript, Graphs->GetOldVersion(), *NewViewScript, Graphs->GetNewVersion());
	Graphs->SetDiff(*Root);
	DiffTree->SetRoot(Root.ToSharedRef());
}

void SNiagaraScriptDiff::OnDiffSelectionChanged(TConstArrayView<const FNiagaraDiffEntry*> Chain)
{
	Graphs->Focus(Chain);
}

ECheckBoxState SNiagaraScriptDiffGraphs::GetLinkGraphViewsState() const
{
	return bLinkGraphViews ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraScriptDiffGraphs::OnLinkGraphViewsChanged(ECheckBoxState NewState)
{
	bLinkGraphViews = NewState == ECheckBoxState::Checked;
	GConfig->SetBool(SNiagaraScriptDiffPrivate::ConfigSection, TEXT("bLinkGraphViews"), bLinkGraphViews, GEditorPerProjectIni);
	UpdateGraphViewLock();
}

void SNiagaraScriptDiffGraphs::UpdateGraphViewLock()
{
	if (!OldPane.IsValid() || !NewPane.IsValid())
	{
		return;
	}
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

void SNiagaraScriptDiffGraphs::BuildDiffResults(const FNiagaraDiffEntry& Entry, const FNiagaraDiffEntry* NodeEntry)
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

	if (Entry.Category == ENiagaraDiffCategory::ScriptParameter && Entry.Locator.ScriptParameterGuid.IsValid() && !Entry.bCosmetic && Entry.CountDifferences(false) > 0)
	{
		AddParameterResults(Entry);
	}

	for (const TSharedRef<FNiagaraDiffEntry>& Child : Entry.Children)
	{
		BuildDiffResults(*Child, NodeEntry);
	}
}

void SNiagaraScriptDiffGraphs::AddParameterResults(const FNiagaraDiffEntry& ParameterEntry)
{
	using namespace SNiagaraScriptDiffPrivate;

	const FName LabelName(*ParameterEntry.Label.ToString());
	const UNiagaraGraph* OldGraph = OldPane->GetGraph();
	const UNiagaraGraph* NewGraph = NewPane->GetGraph();
	const UNiagaraScriptVariable* OldVariable = ParameterEntry.Kind == ENiagaraDiffKind::Added ? nullptr : FindScriptVariable(OldGraph, ParameterEntry.Locator.ScriptParameterGuid, LabelName);
	const UNiagaraScriptVariable* NewVariable = ParameterEntry.Kind == ENiagaraDiffKind::Removed ? nullptr : FindScriptVariable(NewGraph, ParameterEntry.Locator.ScriptParameterGuid, LabelName);
	const TArray<UEdGraphPin*> OldPins = OldVariable ? FindParameterMapPins(OldGraph, OldVariable->Variable.GetName()) : TArray<UEdGraphPin*>();
	const TArray<UEdGraphPin*> NewPins = NewVariable ? FindParameterMapPins(NewGraph, NewVariable->Variable.GetName()) : TArray<UEdGraphPin*>();

	// Pins are paired by node order only so selecting the parameter can jump both graphs at once.
	for (int32 PinIndex = 0; PinIndex < FMath::Max(OldPins.Num(), NewPins.Num()); ++PinIndex)
	{
		FDiffSingleResult Result;
		Result.Pin1 = OldPins.IsValidIndex(PinIndex) ? OldPins[PinIndex] : nullptr;
		Result.Pin2 = NewPins.IsValidIndex(PinIndex) ? NewPins[PinIndex] : nullptr;
		Result.Node1 = Result.Pin1 ? Result.Pin1->GetOwningNode() : nullptr;
		Result.Node2 = Result.Pin2 ? Result.Pin2->GetOwningNode() : nullptr;
		Result.Diff = ParameterEntry.Kind == ENiagaraDiffKind::Container ? EDiffType::PIN_DEFAULT_VALUE : EDiffType::NODE_PIN_COUNT;
		Result.Category = GetDiffCategory(ParameterEntry.Kind);
		Result.DisplayString = ParameterEntry.Label;
		const int32 ResultIndex = DiffResults->Add(Result);
		if (PinIndex == 0)
		{
			DiffResultByEntry.Add(&ParameterEntry, ResultIndex);
		}
	}
}

void SNiagaraScriptDiffGraphs::Focus(TConstArrayView<const FNiagaraDiffEntry*> Chain)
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
