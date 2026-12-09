// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SSHKEntryListWidget.h"

#include "Algo/AllOf.h"
#include "ShaderAuditCore.h"
#include "Framework/Commands/GenericCommands.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "ShaderAuditSession.h"
#include "ShaderCodeLibrary.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SSuggestionTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"
#include "Styling/CoreStyle.h"

#define LOCTEXT_NAMESPACE "SSHKEntryListWidget"

// ============================================================================
// Row widget -- one per visible entry, created on demand by SListView
// ============================================================================

class SSHKEntryRow : public SMultiColumnTableRow<TSharedPtr<int32>>
{
public:
	SLATE_BEGIN_ARGS(SSHKEntryRow) {}
		SLATE_ARGUMENT(FString, Line)
		SLATE_ARGUMENT(const TArray<FName>*, ColumnIds)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable)
	{
		ColumnIds = InArgs._ColumnIds;

		// Pre-split the entry string into columns once per row construction
		InArgs._Line.ParseIntoArray(CachedColumns, TEXT(","), false);

		SMultiColumnTableRow::Construct(SMultiColumnTableRow::FArguments().Padding(FMargin(2.f, 1.f)), OwnerTable);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& InColumnName) override
	{
		check(ColumnIds);
		const int32 ColIdx = ColumnIds->IndexOfByKey(InColumnName);
		const FString& CellText = CachedColumns.IsValidIndex(ColIdx) ? CachedColumns[ColIdx] : FString();

		return SNew(STextBlock)
			.Text(FText::FromString(CellText))
			.Font(FCoreStyle::Get().GetFontStyle("SmallFont"));
	}

private:
	const TArray<FName>* ColumnIds = nullptr;
	TArray<FString> CachedColumns;
};

// ============================================================================
// SSHKEntryListWidget
// ============================================================================

void SSHKEntryListWidget::Construct(const FArguments& InArgs)
{
	OnBuildShaderContextMenuHook = InArgs._OnBuildShaderContextMenu;

	// Parse column IDs from the canonical header line
	{
		TArray<FString> Parts;
		NumSHKColumns = FStableShaderKeyAndValue::HeaderLine().ParseIntoArray(Parts, TEXT(","), false);
		Parts.Add(TEXT("Size"));
		Parts.Add(TEXT("PlatformHash"));
		for (const FString& Part : Parts)
		{
			ColumnIds.Add(FName(*Part));
		}
	}

	// Build header row
	TSharedPtr<SHeaderRow> HeaderRow = SNew(SHeaderRow);
	for (const FName& ColId : ColumnIds)
	{
		HeaderRow->AddColumn(
			SHeaderRow::Column(ColId)
			.DefaultLabel(FText::FromName(ColId))
			.FillWidth(1.f)
		);
	}

	// Keyboard shortcut: Ctrl+C
	CommandList = MakeShared<FUICommandList>();
	CommandList->MapAction(
		FGenericCommands::Get().Copy,
		FExecuteAction::CreateSP(this, &SSHKEntryListWidget::CopySelectedRows),
		FCanExecuteAction::CreateSP(this, &SSHKEntryListWidget::HasSelection));

	ChildSlot
	[
		SNew(SVerticalBox)

		// Filter bar
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.f, 2.f)
		[
			SNew(SHorizontalBox)

			// Hash search (convenience shortcut)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.f, 0.f, 4.f, 0.f)
			[
				SNew(SBox)
				.WidthOverride(220.f)
				[
					SAssignNew(HashSearchBox, SSearchBox)
					.HintText(LOCTEXT("HashSearchHint", "Hash or platform hash contains..."))
					.OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type CommitType)
					{
						if (CommitType != ETextCommit::OnEnter) { return; }
						const FString Hash = Text.ToString().TrimStartAndEnd();
						if (Hash.IsEmpty()) { return; }
						const FText Expression = FText::FromString(FString::Printf(TEXT("shader.hash contains %s || shader.platformhash contains %s"), *Hash, *Hash));
						OnFilterCommitted(Expression, ETextCommit::OnEnter);
						HashSearchBox->SetText(FText::GetEmpty());
					})
				]
			]

			// Full expression filter
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				SNew(SSuggestionTextBox)
				.HintText(LOCTEXT("FilterHint", "Filter: asset.class == Material && shader.type contains BasePass"))
				.OnTextCommitted(FOnTextCommitted::CreateSP(this, &SSHKEntryListWidget::OnFilterCommitted))
				.OnShowingSuggestions_Lambda([this](const FString& Text, TArray<FString>& OutSuggestions)
				{
					GetFilterSuggestions(Text, OutSuggestions);
				})
				.ClearKeyboardFocusOnCommit(false)
			]
		]

		// Filter tags
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.f, 0.f)
		[
			SAssignNew(FilterTagBox, SWrapBox)
			.UseAllottedSize(true)
		]

		// Status line
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.f, 2.f)
		[
			SAssignNew(StatusText, STextBlock)
			.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
		]

		// List view
		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			SAssignNew(ListView, SListView<TSharedPtr<int32>>)
			.ListItemsSource(&VisibleEntryIndices)
			.OnGenerateRow(this, &SSHKEntryListWidget::OnGenerateRow)
			.SelectionMode(ESelectionMode::Multi)
			.HeaderRow(HeaderRow.ToSharedRef())
			.OnKeyDownHandler_Lambda([this](const FGeometry&, const FKeyEvent& KeyEvent) -> FReply
			{
				return CommandList->ProcessCommandBindings(KeyEvent) ? FReply::Handled() : FReply::Unhandled();
			})
			.OnContextMenuOpening_Lambda([this]() -> TSharedPtr<SWidget>
			{
				if (!HasSelection())
				{
					return nullptr;
				}
				FMenuBuilder MenuBuilder(true, CommandList);
				MenuBuilder.AddMenuEntry(FGenericCommands::Get().Copy);

				if (OnBuildShaderContextMenuHook.IsBound() && Session.IsValid())
				{
					TArray<TSharedPtr<int32>> Selected = ListView->GetSelectedItems();
					TArray<FShaderHash> Hashes;
					Hashes.Reserve(Selected.Num());
					for (const TSharedPtr<int32>& Item : Selected)
					{
						if (!Item.IsValid())
						{
							continue;
						}
						const int32 UniqueShaderId = GetUniqueShaderId(*Item);
						if (UniqueShaderId != INDEX_NONE)
						{
							Hashes.Add(Session->UniqueShaders[UniqueShaderId].OutputHash);
						}
					}
					if (!Hashes.IsEmpty())
					{
						FShaderAuditMenuShaderContext ShaderContext;
						ShaderContext.Session = Session.Get();
						ShaderContext.Hashes = MakeArrayView(Hashes);
						OnBuildShaderContextMenuHook.Execute(MenuBuilder, ShaderContext);
					}
				}

				return MenuBuilder.MakeWidget();
			})
		]
	];
}

void SSHKEntryListWidget::SetSession(TSharedPtr<FShaderAuditSession> InSession)
{
	if (Session != InSession)
	{
		ActiveFilters.Empty();
		ActiveFilterStrings.Empty();
		AllEntryIndices.Empty();
	}
	Session = InSession;

	RebuildFilterTags();
	ApplyFilters();
}

// ============================================================================
// Filtering
// ============================================================================

void SSHKEntryListWidget::OnFilterCommitted(const FText& Text, ETextCommit::Type CommitType)
{
	if (CommitType != ETextCommit::OnEnter || !Session.IsValid())
	{
		return;
	}

	const FString Expression = Text.ToString().TrimStartAndEnd();
	if (Expression.IsEmpty())
	{
		return;
	}

	FShaderFilterNode Root;
	FString Error;
	if (!FShaderFilterNode::Parse(Expression, Root, Error))
	{
		UE_LOGF(LogShaderAudit, Warning, "Filter parse error: %ls", *Error);
		return;
	}

	ActiveFilters.Add(MoveTemp(Root));
	ActiveFilterStrings.Add(Expression);
	RebuildFilterTags();
	ApplyFilters();
}

void SSHKEntryListWidget::RemoveFilter(int32 Index)
{
	if (ActiveFilters.IsValidIndex(Index))
	{
		ActiveFilters.RemoveAt(Index);
		ActiveFilterStrings.RemoveAt(Index);
		RebuildFilterTags();
		ApplyFilters();
	}
}

void SSHKEntryListWidget::ApplyFilters()
{
	VisibleEntryIndices.Empty();

	if (!Session.IsValid())
	{
		if (StatusText.IsValid())
		{
			StatusText->SetText(LOCTEXT("NoSession", "No session loaded"));
		}
		if (ListView.IsValid())
		{
			ListView->RequestListRefresh();
		}
		return;
	}

	// Attaching shader archives adds unique shaders after SetSession.
	ArchiveOnlyShaderIds.Reset();
	for (int32 UniqueShaderId = 0; UniqueShaderId < Session->UniqueShaders.Num(); ++UniqueShaderId)
	{
		if (!Session->UniqueShaders[UniqueShaderId].HasSHKEntry())
		{
			ArchiveOnlyShaderIds.Add(UniqueShaderId);
		}
	}
	const int32 NumEntries = Session->StableShaderKeyAndValueArray.Num();
	const int32 Total = NumEntries + ArchiveOnlyShaderIds.Num();
	if (AllEntryIndices.Num() > Total)
	{
		AllEntryIndices.SetNum(Total);
	}
	AllEntryIndices.Reserve(Total);
	for (int32 Idx = AllEntryIndices.Num(); Idx < Total; ++Idx)
	{
		AllEntryIndices.Add(MakeShared<int32>(Idx));
	}

	if (ActiveFilters.Num() == 0)
	{
		// No filters: show all entries (share pre-allocated objects)
		VisibleEntryIndices = AllEntryIndices;
	}
	else
	{
		TBitArray<> Visible;
		BuildVisibleShaders(*Session, ActiveFilters, /*MaxRefCount=*/ 0, Visible);

		for (TConstSetBitIterator<> It(Visible); It; ++It)
		{
			const int32 Idx = It.GetIndex();
			check(AllEntryIndices.IsValidIndex(Idx));
			VisibleEntryIndices.Add(AllEntryIndices[Idx]);
		}

		for (int32 Row = 0; Row < ArchiveOnlyShaderIds.Num(); ++Row)
		{
			const int32 UniqueShaderId = ArchiveOnlyShaderIds[Row];
			if (Algo::AllOf(ActiveFilters, [this, UniqueShaderId](const FShaderFilterNode& Filter) { return Filter.EvaluateUniqueShader(UniqueShaderId, *Session); }))
			{
				VisibleEntryIndices.Add(AllEntryIndices[NumEntries + Row]);
			}
		}
	}

	if (StatusText.IsValid())
	{
		if (ActiveFilters.Num() == 0)
		{
			StatusText->SetText(FText::Format(
				LOCTEXT("StatusAll", "Showing all {0} entries"),
				FText::AsNumber(Total)));
		}
		else
		{
			StatusText->SetText(FText::Format(
				LOCTEXT("StatusFiltered", "Showing {0} of {1} entries"),
				FText::AsNumber(VisibleEntryIndices.Num()),
				FText::AsNumber(Total)));
		}
	}

	// Rows cache their text (OnGenerateRow), and attaching archives changes it: regenerate the visible rows.
	if (ListView.IsValid())
	{
		ListView->RebuildList();
	}
}

void SSHKEntryListWidget::RebuildFilterTags()
{
	if (!FilterTagBox.IsValid())
	{
		return;
	}

	FilterTagBox->ClearChildren();

	for (int32 Idx = 0; Idx < ActiveFilterStrings.Num(); ++Idx)
	{
		const int32 FilterIndex = Idx;

		FilterTagBox->AddSlot()
		.Padding(2.f)
		[
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("ToolPanel.GroupBorder"))
			.Padding(FMargin(6.f, 2.f))
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromString(ActiveFilterStrings[Idx]))
					.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.f, 0.f, 0.f, 0.f)
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.ButtonStyle(FCoreStyle::Get(), "NoBorder")
					.ContentPadding(0)
					.OnClicked_Lambda([this, FilterIndex]() -> FReply
					{
						RemoveFilter(FilterIndex);
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("RemoveFilter", "x"))
						.Font(FCoreStyle::Get().GetFontStyle("SmallFont"))
					]
				]
			]
		];
	}
}

// ============================================================================
// Copy/paste
// ============================================================================

int32 SSHKEntryListWidget::GetUniqueShaderId(int32 RowIndex) const
{
	check(Session.IsValid());
	const int32 NumEntries = Session->StableShaderKeyAndValueArray.Num();
	if (RowIndex >= 0 && RowIndex < NumEntries)
	{
		return Session->ShaderHashToIndex.FindChecked(Session->StableShaderKeyAndValueArray[RowIndex].OutputHash);
	}
	return ArchiveOnlyShaderIds.IsValidIndex(RowIndex - NumEntries) ? ArchiveOnlyShaderIds[RowIndex - NumEntries] : INDEX_NONE;
}

FString SSHKEntryListWidget::FormatRowAsCSV(int32 RowIndex) const
{
	const int32 UniqueShaderId = GetUniqueShaderId(RowIndex);
	if (UniqueShaderId == INDEX_NONE)
	{
		return FString();
	}
	const FShaderAuditSession::FUniqueShader& Shader = Session->UniqueShaders[UniqueShaderId];

	FString Line;
	if (RowIndex < Session->StableShaderKeyAndValueArray.Num())
	{
		Line = Session->StableShaderKeyAndValueArray[RowIndex].ToString();
		Line += TEXT(',');
	}
	else
	{
		static const FName OutputHashColumnId(TEXT("OutputHash"));
		for (int32 ColumnIndex = 0; ColumnIndex < NumSHKColumns; ++ColumnIndex)
		{
			Line += ColumnIds[ColumnIndex] == OutputHashColumnId ? Shader.OutputHash.ToString() : FString(TEXT("<unknown>"));
			Line += TEXT(',');
		}
	}

	if (Shader.CompressedSize > 0)
	{
		Line += FString::Printf(TEXT("%u"), Shader.CompressedSize);
	}
	Line += TEXT(',');
	Line += BytesToHexLower(Shader.PlatformHash.GetData(), Shader.PlatformHash.Num());
	if (!Shader.PlatformHashSecondary.IsEmpty())
	{
		Line += TEXT(';');
		Line += BytesToHexLower(Shader.PlatformHashSecondary.GetData(), Shader.PlatformHashSecondary.Num());
	}
	return Line;
}

void SSHKEntryListWidget::CopySelectedRows()
{
	if (!Session.IsValid() || !ListView.IsValid())
	{
		return;
	}

	TArray<TSharedPtr<int32>> Selected = ListView->GetSelectedItems();
	if (Selected.Num() == 0)
	{
		return;
	}

	FString Clipboard;

	// Header row
	Clipboard += FString::JoinBy(ColumnIds, TEXT(","), [](FName ColumnId) { return ColumnId.ToString(); });
	Clipboard += TEXT("\n");

	// Data rows
	for (const TSharedPtr<int32>& Item : Selected)
	{
		if (Item.IsValid())
		{
			Clipboard += FormatRowAsCSV(*Item);
			Clipboard += TEXT("\n");
		}
	}

	FPlatformApplicationMisc::ClipboardCopy(*Clipboard);
}

bool SSHKEntryListWidget::HasSelection() const
{
	return ListView.IsValid() && ListView->GetNumItemsSelected() > 0;
}

// ============================================================================
// Row generation
// ============================================================================

TSharedRef<ITableRow> SSHKEntryListWidget::OnGenerateRow(TSharedPtr<int32> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(SSHKEntryRow, OwnerTable)
		.Line(Item.IsValid() && Session.IsValid() ? FormatRowAsCSV(*Item) : FString())
		.ColumnIds(&ColumnIds);
}

// ============================================================================
// Filter suggestions (lightweight version)
// ============================================================================

void SSHKEntryListWidget::GetFilterSuggestions(const FString& Text, TArray<FString>& OutSuggestions)
{
	GetShaderFilterSuggestions(Text, Session.Get(), OutSuggestions);
}

#undef LOCTEXT_NAMESPACE
