// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::SandboxedEditing
{
class FFilterSandboxViewModel;

class SBrowserFilters : public SCompoundWidget
{
public:
	
	SLATE_BEGIN_ARGS(SBrowserFilters) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedPtr<FFilterSandboxViewModel>& InFilterSandboxViewModel);
	
private:
	
	/** Knows how to filter sandbox items. */
	TSharedPtr<FFilterSandboxViewModel> FilterSandboxViewModel;
	
	void OnSearchTextChanged(const FText& Text);
	void OnSearchTextCommitted(const FText& InFilterText, ETextCommit::Type Arg);
};
}

