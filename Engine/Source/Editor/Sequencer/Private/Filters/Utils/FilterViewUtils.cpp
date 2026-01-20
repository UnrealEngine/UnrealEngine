// Copyright Epic Games, Inc. All Rights Reserved.

#include "FilterViewUtils.h"

#include "Filters/ISequencerTrackFilters.h"
#include "Filters/Widgets/SFilterExpressionHelpDialog.h"
#include "Filters/Widgets/SSequencerCustomTextFilterDialog.h"
#include "Templates/SharedPointer.h"

#define LOCTEXT_NAMESPACE "FilterViewUtils"

namespace UE::Sequencer
{
void OpenDialog_SaveCurrentFilterSetAsCustomTextFilter(const TSharedRef<ISequencerTrackFilters>& InFilterBar)
{
	FCustomTextFilterData CustomTextFilterData;
	CustomTextFilterData.FilterString = FText::FromString(InFilterBar->GenerateTextFilterStringFromEnabledFilters());
	if (CustomTextFilterData.FilterLabel.IsEmpty())
	{
		CustomTextFilterData.FilterLabel = LOCTEXT("NewFilterName", "New Filter Name");
	}

	SSequencerCustomTextFilterDialog::CreateWindow_AddCustomTextFilter(InFilterBar, MoveTemp(CustomTextFilterData));
}

void OpenDialog_TextExpressionHelp(const TSharedRef<ISequencerTrackFilters>& InFilterBar)
{
	FFilterExpressionHelpDialogConfig Config;
	Config.IdentifierName = TEXT("SequencerCustomTextFilterHelp");
	Config.DialogTitle = LOCTEXT("SequencerCustomTextFilterHelp", "Sequencer Custom Text Filter Help");
	Config.TextFilterExpressionContexts = InFilterBar->GetTextFilterExpressionContexts();

	SFilterExpressionHelpDialog::Open(MoveTemp(Config));
}
}

#undef LOCTEXT_NAMESPACE