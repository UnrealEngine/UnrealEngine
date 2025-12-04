// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Internationalization/Text.h"
#include "Misc/Attribute.h"
#include "UObject/NameTypes.h"
#include "Widgets/Views/SHeaderRow.h"

namespace UE::SandboxedEditing
{
/** Args for making a column widget in a row. */
template<typename TRowData>
struct TMakeColumnWidgetArgs
{
	/** The row data for this column widget */
	const TRowData& RowData;
		
	/** Text that is being searched */
	TAttribute<FText> HighlightText;
	
	/** Whether the row is currently selected in the SListView. Required for some widgets, e.g. SInlineEditableTextBlock. */
	FIsSelected IsSelectedDelegate;

	explicit TMakeColumnWidgetArgs(const TRowData& InRowData, TAttribute<FText> InHighlightText, FIsSelected InIsSelectedDelegate)
		: RowData(InRowData)
		, HighlightText(MoveTemp(InHighlightText))
		, IsSelectedDelegate(MoveTemp(InIsSelectedDelegate))
	{}
};

/** Interface for creating Slate widgets for a column. */
template<typename TRowData, typename TMakeColumnArgs = TMakeColumnWidgetArgs<TRowData>>
class IColumnWidgetFactory
{
public:
	
	using FMakeColumnWidgetArgs = TMakeColumnArgs;
	
	/** @return Info required to construct the column. */
	virtual SHeaderRow::FColumn::FArguments MakeColumnArguments() = 0;
	
	/** @return Widget that should be put into the row for this column */
	virtual TSharedRef<SWidget> MakeColumnWidget(const FMakeColumnWidgetArgs& InArgs) = 0;

	virtual ~IColumnWidgetFactory() = default;
};
}
