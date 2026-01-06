// Copyright Epic Games, Inc. All Rights Reserved.

#include "NameSandboxColumn.h"

#include "Features/Browser/ViewModels/List/SandboxColumns.h"
#include "Features/Browser/ViewModels/List/SandboxListItem.h"
#include "Framework/Models/SandboxInfo.h"
#include "SandboxedEditingStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Views/SHeaderRow.h"

#define LOCTEXT_NAMESPACE "FNameSandboxColumn"

namespace UE::SandboxedEditing
{
void FNameSandboxColumn::PopulateSearchTerms(const TSharedPtr<FSandboxListItem>& InRowData, TArray<FString>& OutSearchTerms) const
{
	OutSearchTerms.Add(InRowData->SandboxInfo.Name);
}

SHeaderRow::FColumn::FArguments FNameSandboxColumn::MakeColumnArguments()
{
	return SHeaderRow::FColumn::FArguments()
		.ColumnId(NameSandboxColumn)
		.FillWidth(FSandboxedEditingStyle::Get().GetFloat("SandboxedEditing.Browser.NameColumn.FillWidth"))
		.DefaultLabel(LOCTEXT("Name.Label", "Sandbox"))
		.ToolTipText(LOCTEXT("Name.Description", "The name of this sandbox"))
		.ShouldGenerateWidget(true);
}

TSharedRef<SWidget> FNameSandboxColumn::MakeColumnWidget(const FMakeSandboxColumnWidgetArgs& InArgs)
{
	return SNew(SBox)
		.VAlign(VAlign_Center)
		.Padding(FSandboxedEditingStyle::Get().GetMargin("SandboxedEditing.Browser.NameColumn.Padding"))
		[
			SNew(SInlineEditableTextBlock)
			.Text_Lambda([RowData = InArgs.RowData] { return FText::AsCultureInvariant(RowData->SandboxInfo.Name); })
			.ToolTipText_Lambda([RowData = InArgs.RowData]
			{
				const FString& Description = RowData->SandboxInfo.Description;
				return !Description.IsEmpty()
					? FText::AsCultureInvariant(Description) 
					: LOCTEXT("NoDescription", "This sandbox has no user-provided description");
			})
			.HighlightText(InArgs.HighlightText)
			//.OnTextCommitted(this, &SSessionRow::OnSessionNameCommitted) TODO DP: Implement renaming
			.IsReadOnly(false)
			.IsSelected(InArgs.IsSelectedDelegate)
			//.OnVerifyTextChanged(this, &SSessionRow::OnValidatingSessionName) TODO DP: Implement renaming
			//.Font(FontInfo) TODO DP: Change font based on whether active
			//.ColorAndOpacity(FontColor) TODO DP: Change font based on whether active
		];
}
}

#undef LOCTEXT_NAMESPACE