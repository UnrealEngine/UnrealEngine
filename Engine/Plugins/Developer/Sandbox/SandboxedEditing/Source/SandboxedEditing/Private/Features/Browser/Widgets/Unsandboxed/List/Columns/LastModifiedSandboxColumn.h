// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SandboxColumns.h"

namespace UE::SandboxedEditing
{
/** Displays when the sandbox was last modified. */
class FLastModifiedSandboxColumn : public ISandboxColumnBehavior, public ISandboxWidgetFactory
{
public:
	
	//~ Begin ISandboxColumnBehavior Interface
	virtual void PopulateSearchTerms(const TSharedRef<FSandboxListItem>& InRowData, TArray<FString>& OutSearchTerms) const override;
	//~ End ISandboxColumnBehavior Interface
	
	//~ Begin ISandboxWidgetFactory Interface
	virtual SHeaderRow::FColumn::FArguments MakeColumnArguments() override;
	virtual TSharedRef<SWidget> MakeColumnWidget(const FMakeColumnWidgetArgs& InArgs) override;
	//~ End ISandboxWidgetFactory Interface
};
}

