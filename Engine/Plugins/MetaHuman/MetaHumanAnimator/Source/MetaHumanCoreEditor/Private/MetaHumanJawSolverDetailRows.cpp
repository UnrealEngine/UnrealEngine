// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanJawSolverDetailRows.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "SWarningOrErrorBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MetaHumanJawSolverDetailRows"

namespace UE::MetaHuman
{

void AddJawSolverTypeRows(IDetailCategoryBuilder& InCategory, const TAttribute<EVisibility>& InTypeRowVisibility, const TAttribute<EVisibility>& InNoPreviewWarningVisibility, const TAttribute<FText>& InJawSolverTypeText)
{
	InCategory.AddCustomRow(LOCTEXT("JawSolverTypeRowFilter", "Jaw Solver Type"))
		.Visibility(InTypeRowVisibility)
		.NameContent()
		[
			SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(LOCTEXT("JawSolverTypeLabel", "Jaw Solver Type"))
		]
		.ValueContent()
		[
			SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(InJawSolverTypeText)
				.IsEnabled(false)
		];

	InCategory.AddCustomRow(LOCTEXT("NoPreviewSolversRowFilter", "No Preview Solvers Warning"))
		.Visibility(InNoPreviewWarningVisibility)
		.WholeRowContent()
		[
			SNew(SWarningOrErrorBox)
				.MessageStyle(EMessageStyle::Warning)
				.Message(LOCTEXT("NoPreviewSolversWarning", "WARNING: no preview solvers trained"))
		];
}

}

#undef LOCTEXT_NAMESPACE
