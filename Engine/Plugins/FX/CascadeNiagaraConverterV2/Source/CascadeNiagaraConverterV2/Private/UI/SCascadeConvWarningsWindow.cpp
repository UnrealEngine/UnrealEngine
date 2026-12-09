// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UI/SCascadeConvWarningsWindow.h"

#include "Tools/CascadeConvConversionReport.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "NiagaraMessages.h" // ENiagaraMessageSeverity
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "CascadeConvWarningsWindow"

namespace SCascadeConvWarningsWindowPrivate
{
	const FName ColumnSeverity(TEXT("Severity"));
	const FName ColumnAsset(TEXT("Asset"));
	const FName ColumnEmitter(TEXT("Emitter"));
	const FName ColumnMessage(TEXT("Message"));

	FText SeverityText(ENiagaraMessageSeverity Severity)
	{
		switch (Severity)
		{
			case ENiagaraMessageSeverity::CriticalError: return LOCTEXT("SeverityCritical", "Critical");
			case ENiagaraMessageSeverity::Error:         return LOCTEXT("SeverityError", "Error");
			case ENiagaraMessageSeverity::PerformanceWarning: return LOCTEXT("SeverityPerf", "Perf");
			case ENiagaraMessageSeverity::Warning:       return LOCTEXT("SeverityWarning", "Warning");
			default:                                     return LOCTEXT("SeverityInfo", "Info");
		}
	}
}

/** Row widget: one material change or warning/error across the Severity/Asset/Emitter/Message columns. */
class SCascadeConvWarningRowWidget : public SMultiColumnTableRow<TSharedPtr<FCascadeConvWarningRow>>
{
public:
	SLATE_BEGIN_ARGS(SCascadeConvWarningRowWidget) {}
		SLATE_ARGUMENT(TSharedPtr<FCascadeConvWarningRow>, Row)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable)
	{
		Row = InArgs._Row;
		SMultiColumnTableRow<TSharedPtr<FCascadeConvWarningRow>>::Construct(FSuperRowType::FArguments(), OwnerTable);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
	{
		using namespace SCascadeConvWarningsWindowPrivate;

		FText Value;
		if (ColumnName == ColumnSeverity) { Value = SeverityText(Row->Severity); }
		else if (ColumnName == ColumnAsset) { Value = FText::FromString(Row->AssetPath); }
		else if (ColumnName == ColumnEmitter) { Value = FText::FromString(Row->EmitterName); }
		else { Value = FText::FromString(Row->Message); }

		return SNew(SBox).Padding(4.0f, 2.0f)
			[
				SNew(STextBlock).Text(Value).AutoWrapText(ColumnName == ColumnMessage)
			];
	}

private:
	TSharedPtr<FCascadeConvWarningRow> Row;
};

void SCascadeConvWarningsWindow::Construct(const FArguments& InArgs)
{
	using namespace SCascadeConvWarningsWindowPrivate;

	Rows = InArgs._Rows;

	// BuildRows() already sorts asset -> emitter -> message, so start reflecting an ascending Asset sort.
	SortColumnId = ColumnAsset;
	SortMode = EColumnSortMode::Ascending;

	TSharedRef<SWidget> Content = SNullWidget::NullWidget;
	if (Rows.Num() > 0)
	{
		ListView = SNew(SListView<TSharedPtr<FCascadeConvWarningRow>>)
			.ListItemsSource(&Rows)
			.OnGenerateRow(this, &SCascadeConvWarningsWindow::OnGenerateRow)
			.SelectionMode(ESelectionMode::Multi)
			.OnContextMenuOpening(this, &SCascadeConvWarningsWindow::OnContextMenuOpening)
			.HeaderRow(
				SNew(SHeaderRow)
				+ SHeaderRow::Column(ColumnSeverity).DefaultLabel(LOCTEXT("ColSeverity", "Severity")).FixedWidth(70.0f)
					.SortMode(this, &SCascadeConvWarningsWindow::GetColumnSortMode, ColumnSeverity)
					.OnSort(this, &SCascadeConvWarningsWindow::OnColumnSortModeChanged)
				+ SHeaderRow::Column(ColumnAsset).DefaultLabel(LOCTEXT("ColAsset", "Asset")).FillWidth(0.3f)
					.SortMode(this, &SCascadeConvWarningsWindow::GetColumnSortMode, ColumnAsset)
					.OnSort(this, &SCascadeConvWarningsWindow::OnColumnSortModeChanged)
				+ SHeaderRow::Column(ColumnEmitter).DefaultLabel(LOCTEXT("ColEmitter", "Emitter")).FillWidth(0.2f)
					.SortMode(this, &SCascadeConvWarningsWindow::GetColumnSortMode, ColumnEmitter)
					.OnSort(this, &SCascadeConvWarningsWindow::OnColumnSortModeChanged)
				+ SHeaderRow::Column(ColumnMessage).DefaultLabel(LOCTEXT("ColMessage", "Message")).FillWidth(0.5f)
					.SortMode(this, &SCascadeConvWarningsWindow::GetColumnSortMode, ColumnMessage)
					.OnSort(this, &SCascadeConvWarningsWindow::OnColumnSortModeChanged));

		Content = SNew(SVerticalBox)
			+ SVerticalBox::Slot().FillHeight(1.0f)
			[
				ListView.ToSharedRef()
			]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(0.0f, 8.0f, 0.0f, 0.0f)
			[
				SNew(SButton)
				.ContentPadding(FAppStyle::GetMargin("StandardDialog.ContentPadding"))
				.Text(LOCTEXT("Copy", "Copy to Clipboard"))
				.ToolTipText(LOCTEXT("CopyTooltip", "Copy every row (in the current sort order) to the clipboard as tab-separated text."))
				.OnClicked(this, &SCascadeConvWarningsWindow::OnCopyClicked)
			];
	}
	else
	{
		Content = SNew(STextBlock).Text(LOCTEXT("NoWarnings", "The conversion produced no material changes, warnings or errors."));
	}

	SWindow::Construct(SWindow::FArguments()
		.Title(LOCTEXT("Title", "Convert To Niagara (V2) - Conversion Summary"))
		.ClientSize(FVector2f(900.0f, 500.0f))
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.Padding(8.0f)
			[
				Content
			]
		]);
}

EColumnSortMode::Type SCascadeConvWarningsWindow::GetColumnSortMode(FName ColumnId) const
{
	return ColumnId == SortColumnId ? SortMode : EColumnSortMode::None;
}

void SCascadeConvWarningsWindow::OnColumnSortModeChanged(EColumnSortPriority::Type SortPriority, const FName& ColumnId, EColumnSortMode::Type NewSortMode)
{
	SortColumnId = ColumnId;
	SortMode = NewSortMode;
	SortRows();
	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
}

void SCascadeConvWarningsWindow::SortRows()
{
	using namespace SCascadeConvWarningsWindowPrivate;

	const bool bAscending = SortMode != EColumnSortMode::Descending;
	const FName Column = SortColumnId;
	Rows.Sort([bAscending, Column](const TSharedPtr<FCascadeConvWarningRow>& A, const TSharedPtr<FCascadeConvWarningRow>& B)
		{
			int32 Compare = 0;
			if (Column == ColumnSeverity) { Compare = static_cast<int32>(A->Severity) - static_cast<int32>(B->Severity); }
			else if (Column == ColumnEmitter) { Compare = A->EmitterName.Compare(B->EmitterName); }
			else if (Column == ColumnMessage) { Compare = A->Message.Compare(B->Message); }
			else { Compare = A->AssetPath.Compare(B->AssetPath); }

			// Stable tiebreak so equal primary keys keep the asset -> emitter -> message ordering.
			if (Compare == 0) { Compare = A->AssetPath.Compare(B->AssetPath); }
			if (Compare == 0) { Compare = A->EmitterName.Compare(B->EmitterName); }
			if (Compare == 0) { Compare = A->Message.Compare(B->Message); }

			return bAscending ? Compare < 0 : Compare > 0;
		});
}

FReply SCascadeConvWarningsWindow::OnCopyClicked()
{
	CopyRowsToClipboard(Rows);
	return FReply::Handled();
}

TSharedPtr<SWidget> SCascadeConvWarningsWindow::OnContextMenuOpening()
{
	const int32 NumSelected = ListView.IsValid() ? ListView->GetNumItemsSelected() : 0;

	FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
	MenuBuilder.AddMenuEntry(
		NumSelected > 0 ? FText::Format(LOCTEXT("CopySelectedFmt", "Copy {0} Selected Row(s)"), FText::AsNumber(NumSelected)) : LOCTEXT("CopyAll", "Copy All Rows"),
		LOCTEXT("CopyRowsTooltip", "Copy the selected rows (or all rows if none are selected) to the clipboard as tab-separated text."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateLambda(
			[this]()
			{
				const TArray<TSharedPtr<FCascadeConvWarningRow>> Selected = ListView.IsValid() ? ListView->GetSelectedItems() : TArray<TSharedPtr<FCascadeConvWarningRow>>();
				CopyRowsToClipboard(Selected.Num() > 0 ? Selected : Rows);
			})));

	return MenuBuilder.MakeWidget();
}

void SCascadeConvWarningsWindow::CopyRowsToClipboard(const TArray<TSharedPtr<FCascadeConvWarningRow>>& RowsToCopy) const
{
	using namespace SCascadeConvWarningsWindowPrivate;

	FString Text = TEXT("Severity\tAsset\tEmitter\tMessage\r\n");
	for (const TSharedPtr<FCascadeConvWarningRow>& Row : RowsToCopy)
	{
		Text += FString::Printf(TEXT("%s\t%s\t%s\t%s\r\n"),
			*SeverityText(Row->Severity).ToString(), *Row->AssetPath, *Row->EmitterName, *Row->Message);
	}
	FPlatformApplicationMisc::ClipboardCopy(*Text);
}

TSharedRef<ITableRow> SCascadeConvWarningsWindow::OnGenerateRow(TSharedPtr<FCascadeConvWarningRow> Row, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(SCascadeConvWarningRowWidget, OwnerTable).Row(Row);
}

TArray<TSharedPtr<FCascadeConvWarningRow>> SCascadeConvWarningsWindow::BuildRows(const TArray<FCascadeConvConversionReport>& Reports)
{
	TArray<TSharedPtr<FCascadeConvWarningRow>> Result;
	for (const FCascadeConvConversionReport& Report : Reports)
	{
		for (const CascadeConvMaterials::FMaterialChange& Change : Report.MaterialChanges)
		{
			TSharedPtr<FCascadeConvWarningRow> NewRow = MakeShared<FCascadeConvWarningRow>();
			NewRow->AssetPath = Report.SourceAssetPath;
			NewRow->Message = FText::Format(
				Change.bCreated ? LOCTEXT("CreatedMaterial", "Created material {0}; enabled usages: {1}.")
					: LOCTEXT("UpdatedMaterial", "Updated material {0}; enabled usages: {1}."),
				FText::FromString(Change.MaterialPath), FText::FromString(FString::Join(Change.AddedUsages, TEXT(", ")))).ToString();
			NewRow->Severity = ENiagaraMessageSeverity::Info;
			Result.Add(NewRow);
		}
		for (const FCascadeConvEmitterReport& Emitter : Report.Emitters)
		{
			for (const FCascadeConvMessage& Message : Emitter.Messages)
			{
				if (Message.bIsVerbose || Message.MessageSeverity == ENiagaraMessageSeverity::Info)
				{
					continue;
				}

				TSharedPtr<FCascadeConvWarningRow> NewRow = MakeShared<FCascadeConvWarningRow>();
				NewRow->AssetPath = Report.SourceAssetPath;
				NewRow->EmitterName = Emitter.EmitterName;
				NewRow->Message = Message.Message;
				NewRow->Severity = Message.MessageSeverity;
				Result.Add(NewRow);
			}
		}
	}

	Result.Sort([](const TSharedPtr<FCascadeConvWarningRow>& A, const TSharedPtr<FCascadeConvWarningRow>& B)
		{
			if (A->AssetPath != B->AssetPath) { return A->AssetPath < B->AssetPath; }
			if (A->EmitterName != B->EmitterName) { return A->EmitterName < B->EmitterName; }
			return A->Message < B->Message;
		});

	return Result;
}

void SCascadeConvWarningsWindow::Show(const TArray<FCascadeConvConversionReport>& Reports)
{
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}

	TSharedRef<SCascadeConvWarningsWindow> Window = SNew(SCascadeConvWarningsWindow).Rows(BuildRows(Reports));
	FSlateApplication::Get().AddWindow(Window);
}

#undef LOCTEXT_NAMESPACE
