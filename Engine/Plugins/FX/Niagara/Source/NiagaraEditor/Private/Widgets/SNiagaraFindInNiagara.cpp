// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SNiagaraFindInNiagara.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ContentBrowserModule.h"
#include "Editor.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "Framework/Application/SlateApplication.h"
#include "IContentBrowserSingleton.h"
#include "NiagaraEditorCommon.h"
#include "NiagaraEditorModule.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SNiagaraFindInNiagara"

namespace NiagaraFindInNiagaraUI
{
	static const FName ColumnId_Asset("Asset");
	static const FName ColumnId_Node("Node");
	static const FName ColumnId_Match("Match");
	static const FName ColumnId_Location("Location");
	static const FName ColumnId_Browse("Browse");

	class SFindRow : public SMultiColumnTableRow<TSharedPtr<SNiagaraFindInNiagara::FHitRow>>
	{
	public:
		SLATE_BEGIN_ARGS(SFindRow) {}
			SLATE_ARGUMENT(TSharedPtr<SNiagaraFindInNiagara::FHitRow>, Row)
			SLATE_ARGUMENT(TWeakPtr<SNiagaraFindInNiagara>, Owner)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView)
		{
			Row = InArgs._Row;
			Owner = InArgs._Owner;
			SMultiColumnTableRow<TSharedPtr<SNiagaraFindInNiagara::FHitRow>>::Construct(FSuperRowType::FArguments(), InOwnerTableView);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
		{
			const TSharedPtr<SNiagaraFindInNiagara> Pinned = Owner.Pin();
			const SNiagaraFindInNiagara::FFindHit* Hit = Pinned.IsValid() && Row.IsValid() ? Pinned->GetHit(Row->HitIndex) : nullptr;
			if (Hit == nullptr)
			{
				return SNullWidget::NullWidget;
			}

			if (ColumnName == ColumnId_Asset)
			{
				const int32 HitIndex = Row->HitIndex;
				TWeakPtr<SNiagaraFindInNiagara> WeakOwner = Owner;
				const UObject* Asset = Hit->OwningAsset.Get();
				const FText AssetText = FText::FromString(Asset != nullptr ? Asset->GetName() : TEXT("(missing asset)"));
				return SNew(SBox).Padding(4.0f, 0.0f).VAlign(VAlign_Center)
					[
						SNew(SHyperlink).Text(AssetText)
						.ToolTipText(LOCTEXT("OpenAssetTooltip", "Open this asset in its editor"))
						.OnNavigate_Lambda(
							[WeakOwner, HitIndex]
							{
								if (const TSharedPtr<SNiagaraFindInNiagara> P = WeakOwner.Pin()) { P->OpenAssetEditorFor(HitIndex); }
							})
					];
			}
			if (ColumnName == ColumnId_Node)
			{
				return SNew(SBox).Padding(4.0f, 0.0f).VAlign(VAlign_Center)
					[ SNew(STextBlock).Text(FText::FromString(Hit->NodeTitle)) ];
			}
			if (ColumnName == ColumnId_Match)
			{
				return SNew(SBox).Padding(4.0f, 0.0f).VAlign(VAlign_Center)
					[ SNew(STextBlock).Text(FText::FromString(Hit->MatchedText)) ];
			}
			if (ColumnName == ColumnId_Location)
			{
				return SNew(SBox).Padding(4.0f, 0.0f).VAlign(VAlign_Center)
					[ SNew(STextBlock).Text(FText::FromString(Hit->LocationLabel)) ];
			}
			if (ColumnName == ColumnId_Browse)
			{
				const int32 HitIndex = Row->HitIndex;
				TWeakPtr<SNiagaraFindInNiagara> WeakOwner = Owner;
				return SNew(SBox).Padding(2.0f, 0.0f).HAlign(HAlign_Center).VAlign(VAlign_Center)
					[
						SNew(SButton).ButtonStyle(FAppStyle::Get(), "SimpleButton")
						.ToolTipText(LOCTEXT("BrowseTooltip", "Sync the Content Browser to this asset"))
						.OnClicked_Lambda(
							[WeakOwner, HitIndex]
							{
								if (const TSharedPtr<SNiagaraFindInNiagara> P = WeakOwner.Pin()) { P->BrowseToAssetFor(HitIndex); }
								return FReply::Handled();
							})
						[
							SNew(SImage).Image(FAppStyle::Get().GetBrush("Icons.BrowseContent"))
							.DesiredSizeOverride(FVector2D(14.0f, 14.0f)).ColorAndOpacity(FSlateColor::UseSubduedForeground())
						]
					];
			}
			return SNullWidget::NullWidget;
		}

	private:
		TSharedPtr<SNiagaraFindInNiagara::FHitRow> Row;
		TWeakPtr<SNiagaraFindInNiagara> Owner;
	};
}

void SNiagaraFindInNiagara::Construct(const FArguments& InArgs)
{
	StatusText = LOCTEXT("StatusIdle", "Enter a query and press Search. Space-separated tokens (all must match, case-insensitive); * and ? wildcards supported.");

	ChildSlot
	[
		SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(8.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[ SNew(STextBlock).Text(LOCTEXT("QueryLabel", "Search:")) ]
				+ SHorizontalBox::Slot().FillWidth(1.0f)
				[
					SAssignNew(QueryBox, SSearchBox).HintText(LOCTEXT("QueryHint", "e.g. Particles.Color — space-separated tokens, * / ? wildcards (use *Color* to match substring)"))
					.OnTextCommitted(this, &SNiagaraFindInNiagara::OnQueryCommitted)
					.OnTextChanged(this, &SNiagaraFindInNiagara::OnQueryChanged)
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[ SNew(STextBlock).Text(LOCTEXT("FilterLabel", "Asset name filter:")) ]
				+ SHorizontalBox::Slot().FillWidth(1.0f)
				[
					SNew(SSearchBox).HintText(LOCTEXT("FilterHint", "Empty = all. Substring or * / ? wildcards (e.g. FX_*)"))
					.OnTextChanged(this, &SNiagaraFindInNiagara::OnAssetFilterChanged)
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 12.0f, 0.0f)
				[
					SNew(SCheckBox).IsChecked(this, &SNiagaraFindInNiagara::GetIncludeSystemsState)
					.OnCheckStateChanged(this, &SNiagaraFindInNiagara::OnIncludeSystemsChanged)
					[ SNew(STextBlock).Text(LOCTEXT("IncludeSystems", "Systems")) ]
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 12.0f, 0.0f)
				[
					SNew(SCheckBox).IsChecked(this, &SNiagaraFindInNiagara::GetIncludeEmittersState)
					.OnCheckStateChanged(this, &SNiagaraFindInNiagara::OnIncludeEmittersChanged)
					[ SNew(STextBlock).Text(LOCTEXT("IncludeEmitters", "Emitters")) ]
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SCheckBox).IsChecked(this, &SNiagaraFindInNiagara::GetIncludeScriptsState)
					.OnCheckStateChanged(this, &SNiagaraFindInNiagara::OnIncludeScriptsChanged)
					[ SNew(STextBlock).Text(LOCTEXT("IncludeScripts", "Scripts (modules)")) ]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 8.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[
					SNew(SButton).Text(LOCTEXT("SearchButton", "Search"))
					.Visibility(this, &SNiagaraFindInNiagara::GetSearchButtonVisibility)
					.IsEnabled(this, &SNiagaraFindInNiagara::IsSearchReady)
					.OnClicked(this, &SNiagaraFindInNiagara::OnSearchClicked)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[
					SNew(SButton).Text(LOCTEXT("CancelButton", "Cancel"))
					.Visibility(this, &SNiagaraFindInNiagara::GetCancelButtonVisibility)
					.OnClicked(this, &SNiagaraFindInNiagara::OnCancelClicked)
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 6.0f, 0.0f)
				[ SNew(SThrobber).Visibility(this, &SNiagaraFindInNiagara::GetCancelButtonVisibility) ]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[ SNew(STextBlock).Text(this, &SNiagaraFindInNiagara::GetStatusText) ]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 4.0f, 0.0f, 0.0f) [ SNew(SSeparator) ]
			+ SVerticalBox::Slot().FillHeight(1.0f).Padding(0.0f, 4.0f, 0.0f, 0.0f)
			[
				SAssignNew(ListView, SListView<TSharedPtr<FHitRow>>).ListItemsSource(&Rows)
				.OnGenerateRow(this, &SNiagaraFindInNiagara::OnGenerateRow).SelectionMode(ESelectionMode::None)
				.HeaderRow
				(
					SNew(SHeaderRow)
					+ SHeaderRow::Column(NiagaraFindInNiagaraUI::ColumnId_Asset).DefaultLabel(LOCTEXT("ColAsset", "Asset")).FillWidth(1.0f)
					+ SHeaderRow::Column(NiagaraFindInNiagaraUI::ColumnId_Node).DefaultLabel(LOCTEXT("ColNode", "Node")).FillWidth(1.0f)
					+ SHeaderRow::Column(NiagaraFindInNiagaraUI::ColumnId_Match).DefaultLabel(LOCTEXT("ColMatch", "Match")).FillWidth(1.0f)
					+ SHeaderRow::Column(NiagaraFindInNiagaraUI::ColumnId_Location).DefaultLabel(LOCTEXT("ColLocation", "Location")).FillWidth(1.2f)
					+ SHeaderRow::Column(NiagaraFindInNiagaraUI::ColumnId_Browse).DefaultLabel(FText::GetEmpty()).FixedWidth(28.0f)
				)
			]
		]
	];
}

FText SNiagaraFindInNiagara::GetStatusText() const
{
	return StatusText;
}

void SNiagaraFindInNiagara::OnQueryCommitted(const FText& NewText, ETextCommit::Type CommitType)
{
	Query = NewText.ToString().TrimStartAndEnd();
	if (CommitType == ETextCommit::OnEnter && IsSearchReady())
	{
		StartAsyncScan();
	}
}

void SNiagaraFindInNiagara::OnQueryChanged(const FText& NewText)
{
	Query = NewText.ToString().TrimStartAndEnd();
}

void SNiagaraFindInNiagara::OnAssetFilterChanged(const FText& NewText)
{
	AssetNameFilter = NewText.ToString().TrimStartAndEnd();
}

bool SNiagaraFindInNiagara::AssetNameMatchesFilter(const FString& AssetName) const
{
	if (AssetNameFilter.IsEmpty()) { return true; }
	if (AssetNameFilter.Contains(TEXT("*")) || AssetNameFilter.Contains(TEXT("?")))
	{
		return AssetName.MatchesWildcard(AssetNameFilter, ESearchCase::IgnoreCase);
	}
	return AssetName.Contains(AssetNameFilter, ESearchCase::IgnoreCase);
}

ECheckBoxState SNiagaraFindInNiagara::GetIncludeSystemsState() const
{
	return bIncludeSystems ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraFindInNiagara::OnIncludeSystemsChanged(ECheckBoxState NewState)
{
	bIncludeSystems = (NewState == ECheckBoxState::Checked);
}

ECheckBoxState SNiagaraFindInNiagara::GetIncludeEmittersState() const
{
	return bIncludeEmitters ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraFindInNiagara::OnIncludeEmittersChanged(ECheckBoxState NewState)
{
	bIncludeEmitters = (NewState == ECheckBoxState::Checked);
}

ECheckBoxState SNiagaraFindInNiagara::GetIncludeScriptsState() const
{
	return bIncludeScripts ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraFindInNiagara::OnIncludeScriptsChanged(ECheckBoxState NewState)
{
	bIncludeScripts = (NewState == ECheckBoxState::Checked);
}

EVisibility SNiagaraFindInNiagara::GetSearchButtonVisibility() const
{
	return SearchTask.IsActive() ? EVisibility::Collapsed : EVisibility::Visible;
}

EVisibility SNiagaraFindInNiagara::GetCancelButtonVisibility() const
{
	return SearchTask.IsActive() ? EVisibility::Visible : EVisibility::Collapsed;
}

bool SNiagaraFindInNiagara::IsSearchReady() const
{
	return !SearchTask.IsActive() && !Query.IsEmpty() && (bIncludeSystems || bIncludeEmitters || bIncludeScripts);
}

FReply SNiagaraFindInNiagara::OnSearchClicked()
{
	StartAsyncScan();
	return FReply::Handled();
}

FReply SNiagaraFindInNiagara::OnCancelClicked()
{
	StopAsyncScan(true);
	return FReply::Handled();
}

void SNiagaraFindInNiagara::StartAsyncScan()
{
	if (SearchTask.IsActive()) { StopAsyncScan(true); }

	Tokens.Reset();
	{
		TArray<FString> Raw;
		Query.ParseIntoArray(Raw, TEXT(" "), true);
		for (const FString& Token : Raw)
		{
			if (!Token.IsEmpty()) { Tokens.Add(Token.ToLower()); }
		}
	}
	if (Tokens.IsEmpty())
	{
		StatusText = LOCTEXT("StatusEmptyQuery", "Query is empty.");
		return;
	}

	Hits.Reset();
	Rows.Reset();
	if (ListView.IsValid()) { ListView->RequestListRefresh(); }

	const FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();
	AssetRegistry.WaitForCompletion();

	TArray<FAssetData> AssetDatas;
	if (bIncludeSystems) { AssetRegistry.GetAssetsByClass(UNiagaraSystem::StaticClass()->GetClassPathName(), AssetDatas); }
	if (bIncludeEmitters) { AssetRegistry.GetAssetsByClass(UNiagaraEmitter::StaticClass()->GetClassPathName(), AssetDatas); }
	if (bIncludeScripts) { AssetRegistry.GetAssetsByClass(UNiagaraScript::StaticClass()->GetClassPathName(), AssetDatas, true); }

	TArray<FSoftObjectPath> Paths;
	Paths.Reserve(AssetDatas.Num());
	for (const FAssetData& Data : AssetDatas)
	{
		if (AssetNameMatchesFilter(Data.AssetName.ToString()))
		{
			Paths.Add(Data.GetSoftObjectPath());
		}
	}

	if (Paths.IsEmpty())
	{
		StatusText = LOCTEXT("StatusNothing", "No Niagara assets to search.");
		return;
	}

	SearchTask.OnAssetReady = FNiagaraAssetSearchTask::FOnAssetReady::CreateSP(this, &SNiagaraFindInNiagara::OnAssetReady);
	SearchTask.OnComplete = FNiagaraAssetSearchTask::FOnSearchComplete::CreateSP(this, &SNiagaraFindInNiagara::OnScanComplete);
	SearchTask.Start(Paths);

	StatusText = FText::Format(LOCTEXT("StatusSearching", "Searching 0 / {0} assets..."), FText::AsNumber(SearchTask.GetTotal()));
	ActiveTimerHandle = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SNiagaraFindInNiagara::TickAsyncScan));
}

void SNiagaraFindInNiagara::StopAsyncScan(bool bUserCancelled)
{
	if (!SearchTask.IsActive()) { return; }
	const int32 Processed = SearchTask.GetProcessed();
	const int32 Total = SearchTask.GetTotal();
	SearchTask.Cancel();
	if (TSharedPtr<FActiveTimerHandle> Timer = ActiveTimerHandle.Pin())
	{
		UnRegisterActiveTimer(Timer.ToSharedRef());
		ActiveTimerHandle.Reset();
	}
	if (bUserCancelled)
	{
		StatusText = FText::Format(LOCTEXT("StatusCancelled", "Search cancelled at {0} / {1} assets ({2} match(es) so far)."),
			FText::AsNumber(Processed), FText::AsNumber(Total), FText::AsNumber(Hits.Num()));
	}
}

EActiveTimerReturnType SNiagaraFindInNiagara::TickAsyncScan(double, float)
{
	if (SearchTask.Tick())
	{
		return EActiveTimerReturnType::Continue;
	}
	ActiveTimerHandle.Reset();
	return EActiveTimerReturnType::Stop;
}

void SNiagaraFindInNiagara::OnAssetReady(UObject* Asset)
{
	const int32 PriorHitCount = Hits.Num();

	if (UNiagaraScript* Script = Cast<UNiagaraScript>(Asset))
	{
		if (bIncludeScripts) { WalkScriptGraph(Script, Script, Script->GetName()); }
	}
	else if (UNiagaraEmitter* Emitter = Cast<UNiagaraEmitter>(Asset))
	{
		if (bIncludeEmitters) { WalkEmitterScripts(Emitter, Emitter, FString()); }
	}
	else if (UNiagaraSystem* System = Cast<UNiagaraSystem>(Asset))
	{
		if (bIncludeSystems) { WalkSystem(System); }
	}

	if (Hits.Num() > PriorHitCount)
	{
		RebuildRows();
	}
	StatusText = FText::Format(LOCTEXT("StatusProgress", "Searching {0} / {1} assets... {2} match(es) found."),
		FText::AsNumber(SearchTask.GetProcessed()), FText::AsNumber(SearchTask.GetTotal()), FText::AsNumber(Hits.Num()));
}

void SNiagaraFindInNiagara::OnScanComplete(int32 NumProcessed)
{
	StatusText = FText::Format(LOCTEXT("StatusComplete", "Search complete: {0} match(es) across {1} asset(s)."),
		FText::AsNumber(Hits.Num()), FText::AsNumber(NumProcessed));
}

void SNiagaraFindInNiagara::WalkSystem(UNiagaraSystem* System)
{
	if (System == nullptr) { return; }
	if (UNiagaraScript* Spawn = System->GetSystemSpawnScript())
	{
		WalkScriptGraph(System, Spawn, TEXT("System Spawn"));
	}
	if (UNiagaraScript* Update = System->GetSystemUpdateScript())
	{
		WalkScriptGraph(System, Update, TEXT("System Update"));
	}
	for (const FNiagaraEmitterHandle& Handle : System->GetEmitterHandles())
	{
		const FVersionedNiagaraEmitter VE = Handle.GetInstance();
		if (UNiagaraEmitter* Inner = VE.Emitter)
		{
			const FString Prefix = FString::Printf(TEXT("Emitter '%s'"), *Inner->GetUniqueEmitterName());
			WalkEmitterScripts(System, Inner, Prefix);
		}
	}
}

void SNiagaraFindInNiagara::WalkEmitterScripts(UObject* OwningAsset, UNiagaraEmitter* Emitter, const FString& EmitterPrefix)
{
	if (Emitter == nullptr) { return; }
	FVersionedNiagaraEmitterData* Data = Emitter->GetEmitterData(FGuid());
	if (Data == nullptr) { return; }

	TArray<UNiagaraScript*> Scripts;
	Data->GetScripts(Scripts, /*bCompilableOnly*/ false, /*bEnabledOnly*/ false);
	for (UNiagaraScript* Script : Scripts)
	{
		if (Script == nullptr) { continue; }
		FString ScriptLabel = Script->GetName();
		const FString Loc = EmitterPrefix.IsEmpty() ? MoveTemp(ScriptLabel) : EmitterPrefix + TEXT(" / ") + ScriptLabel;
		WalkScriptGraph(OwningAsset, Script, Loc);
	}
}

void SNiagaraFindInNiagara::WalkScriptGraph(UObject* OwningAsset, UNiagaraScript* Script, const FString& LocationLabel)
{
	if (Script == nullptr) { return; }
	UNiagaraScriptSourceBase* SrcBase = Script->GetLatestSource();
	UNiagaraScriptSource* Src = Cast<UNiagaraScriptSource>(SrcBase);
	if (Src == nullptr || Src->NodeGraph == nullptr) { return; }
	const int32 PriorHitCount = Hits.Num();
	for (UEdGraphNode* Node : Src->NodeGraph->Nodes)
	{
		if (Node != nullptr) { ProcessNode(OwningAsset, Node, LocationLabel); }
	}
	// Tag the inner script on every hit produced from this graph so the deep-link broadcast can find it.
	for (int32 i = PriorHitCount; i < Hits.Num(); ++i)
	{
		Hits[i].InnerScript = Script;
	}
}

void SNiagaraFindInNiagara::ProcessNode(UObject* OwningAsset, UEdGraphNode* Node, const FString& LocationLabel)
{
	const FString Title = Node->GetNodeTitle(ENodeTitleType::FullTitle).ToString();
	FString Matched;
	if (MatchesAllTokens(Title))
	{
		Matched = Title;
	}
	else if (!Node->NodeComment.IsEmpty() && MatchesAllTokens(Node->NodeComment))
	{
		Matched = Node->NodeComment;
	}
	else
	{
		for (UEdGraphPin* Pin : Node->Pins)
		{
			if (Pin == nullptr) { continue; }
			const FString PinDisplay = Pin->GetDisplayName().ToString();
			if (!PinDisplay.IsEmpty() && MatchesAllTokens(PinDisplay)) { Matched = PinDisplay; break; }
			const FString PinName = Pin->PinName.ToString();
			if (!PinName.IsEmpty() && MatchesAllTokens(PinName)) { Matched = PinName; break; }
			if (!Pin->DefaultValue.IsEmpty() && MatchesAllTokens(Pin->DefaultValue)) { Matched = Pin->DefaultValue; break; }
		}
	}

	if (Matched.IsEmpty()) { return; }

	FFindHit Hit;
	Hit.OwningAsset = OwningAsset;
	Hit.Node = Node;
	Hit.NodeTitle = Title;
	Hit.MatchedText = MoveTemp(Matched);
	Hit.LocationLabel = LocationLabel;
	// InnerScript is set by WalkScriptGraph after this returns (its caller has the script).
	Hits.Add(MoveTemp(Hit));
}

bool SNiagaraFindInNiagara::MatchesAllTokens(const FString& Text) const
{
	if (Tokens.IsEmpty()) { return false; }
	const FString TextLower = Text.ToLower();
	for (const FString& Token : Tokens)
	{
		const bool bWildcard = Token.Contains(TEXT("*")) || Token.Contains(TEXT("?"));
		if (bWildcard)
		{
			// Tokens are already lowered; match against the lowered text. The whole text must match the pattern,
			// so users who want substring behaviour explicitly bracket the pattern with *... (e.g. *Color*).
			if (!TextLower.MatchesWildcard(Token, ESearchCase::CaseSensitive)) { return false; }
		}
		else if (!TextLower.Contains(Token))
		{
			return false;
		}
	}
	return true;
}

void SNiagaraFindInNiagara::RebuildRows()
{
	Rows.Reset();
	Rows.Reserve(Hits.Num());
	for (int32 i = 0; i < Hits.Num(); ++i)
	{
		TSharedPtr<FHitRow> Row = MakeShared<FHitRow>();
		Row->HitIndex = i;
		Rows.Add(MoveTemp(Row));
	}
	if (ListView.IsValid()) { ListView->RequestListRefresh(); }
}

TSharedRef<ITableRow> SNiagaraFindInNiagara::OnGenerateRow(TSharedPtr<FHitRow> Row, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(NiagaraFindInNiagaraUI::SFindRow, OwnerTable)
		.Row(Row).Owner(StaticCastSharedRef<SNiagaraFindInNiagara>(AsShared()));
}

const SNiagaraFindInNiagara::FFindHit* SNiagaraFindInNiagara::GetHit(int32 HitIndex) const
{
	return Hits.IsValidIndex(HitIndex) ? &Hits[HitIndex] : nullptr;
}

void SNiagaraFindInNiagara::OpenAssetEditorFor(int32 HitIndex)
{
	const FFindHit* Hit = GetHit(HitIndex);
	if (Hit == nullptr || GEditor == nullptr) { return; }

	UObject* Asset = Hit->OwningAsset.Get();
	UNiagaraScript* InnerScript = Hit->InnerScript.Get();
	UEdGraphNode* Node = Hit->Node.Get();
	if (Asset == nullptr) { return; }

	if (UAssetEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
	{
		Subsystem->OpenEditorForAsset(Asset);
	}

	// Deep-link: ask any script toolkit listening (the one we just opened, when the asset is a standalone
	// UNiagaraScript) to focus the hit's node. For Emitter/System hits the broadcast has no listener and
	// silently no-ops — the user is left in the asset editor and can navigate the rest of the way manually.
	if (InnerScript != nullptr && Node != nullptr)
	{
		FNiagaraEditorModule& NiagaraEditorModule = FModuleManager::GetModuleChecked<FNiagaraEditorModule>(TEXT("NiagaraEditor"));
		const TSharedRef<FNiagaraScriptGraphNodeToFocusInfo> NodeFocusInfo = MakeShared<FNiagaraScriptGraphNodeToFocusInfo>(Node->NodeGuid);
		const FNiagaraScriptIDAndGraphFocusInfo ScriptIDAndFocus(InnerScript->GetUniqueID(), NodeFocusInfo);
		NiagaraEditorModule.GetOnScriptToolkitsShouldFocusGraphElement().Broadcast(&ScriptIDAndFocus);
	}
}

void SNiagaraFindInNiagara::BrowseToAssetFor(int32 HitIndex)
{
	const FFindHit* Hit = GetHit(HitIndex);
	UObject* Asset = Hit != nullptr ? Hit->OwningAsset.Get() : nullptr;
	if (Asset == nullptr) { return; }
	FContentBrowserModule& ContentBrowser = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
	const TArray<FAssetData> ToBrowse = { FAssetData(Asset) };
	ContentBrowser.Get().SyncBrowserToAssets(ToBrowse);
}

#undef LOCTEXT_NAMESPACE
