// Copyright Epic Games, Inc. All Rights Reserved.

#include "PathFileStateColumn.h"

#include "Features/Browser/ViewModels/FileState/FileStateColumns.h"
#include "Features/Browser/ViewModels/FileState/FileStateItem.h"
#include "SandboxedEditingStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "FPathFileStateColumn"

namespace UE::SandboxedEditing
{
SHeaderRow::FColumn::FArguments FPathFileStateColumn::MakeColumnArguments()
{
	return SHeaderRow::FColumn::FArguments()
		.ColumnId(FilePathColumn)
		.FillWidth(FSandboxedEditingStyle::Get().GetFloat("SandboxedEditing.FileActions.PathColumn.FillWidth"))
		.DefaultLabel(LOCTEXT("Name.Label", "Path"))
		.ToolTipText(LOCTEXT("Name.Description", "The absolute file path to the file"))
		.ShouldGenerateWidget(true);
}

TSharedRef<SWidget> FPathFileStateColumn::MakeColumnWidget(const FMakeFileStateColumnWidgetArgs& InArgs)
{
	const FText AbsPathAsText = FText::AsCultureInvariant(FPaths::ConvertRelativePathToFull(InArgs.RowData->NonSandboxFile));
	return SNew(SBox)
		.VAlign(VAlign_Center)
		.Padding(FSandboxedEditingStyle::Get().GetMargin("SandboxedEditing.FileActions.PathColumn.Padding"))
		[
			SNew(STextBlock)
			.Text(AbsPathAsText)
			.OverflowPolicy(ETextOverflowPolicy::MiddleEllipsis)
		];
}
}

#undef LOCTEXT_NAMESPACE