// Copyright Epic Games, Inc. All Rights Reserved.

#include "SBrowserFilters.h"

#include "Features/Browser/ViewModels/List/FilterSandboxViewModel.h"
#include "Internationalization/Text.h"
#include "Widgets/Input/SSearchBox.h"

#define LOCTEXT_NAMESPACE "SSandboxFilters"

namespace UE::SandboxedEditing
{
void SBrowserFilters::Construct(const FArguments& InArgs, const TSharedPtr<FFilterSandboxViewModel>& InFilterSandboxViewModel)
{
	FilterSandboxViewModel = InFilterSandboxViewModel;
	
	ChildSlot
	[
		SNew(SSearchBox)
		.HintText(LOCTEXT("SearchHint", "Search Sandbox"))
		.OnTextChanged(this, &SBrowserFilters::OnSearchTextChanged)
		.OnTextCommitted(this, &SBrowserFilters::OnSearchTextCommitted)
		.DelayChangeNotificationsWhileTyping(true)
	];
}

void SBrowserFilters::OnSearchTextChanged(const FText& Text)
{
	FilterSandboxViewModel->SetSearchText(Text);
}

void SBrowserFilters::OnSearchTextCommitted(const FText& InFilterText, ETextCommit::Type)
{
	if (!InFilterText.EqualTo(FilterSandboxViewModel->GetSearchText()))
	{
		OnSearchTextChanged(InFilterText);
	}
}
}

#undef LOCTEXT_NAMESPACE