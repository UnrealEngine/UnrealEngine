// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DNA3DetailRows.h"

#include "Layout/Margin.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Types/SlateEnums.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SWidget.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::DNA3Editor
{
	// The details view's own figures: a row is at least PropertyEditorConstants::PropertyRowHeight high, a category's
	// name stands 2 and 4 units in (SDetailCategoryTableRow), a name column's content 20 in and 10 short of its end
	// (DetailWidgetConstants::LeftRowPadding), and a grid line of 1 closes each.
	constexpr float DetailRowHeight = 26.0f;

	TSharedRef<SWidget> MakeDetailCategory(const FText& Name)
	{
		return SNew(SBorder)
			.BorderImage(FAppStyle::Get().GetBrush("DetailsView.GridLine"))
			.Padding(FMargin(0.0f, 0.0f, 0.0f, 1.0f))
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::Get().GetBrush("DetailsView.CategoryTop"))
				.Padding(FMargin(6.0f, 0.0f, 0.0f, 0.0f))
				[
					SNew(SBox)
					.MinDesiredHeight(DetailRowHeight)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.TextStyle(FAppStyle::Get(), "DetailsView.CategoryTextStyle")
						.Font(FAppStyle::Get().GetFontStyle("DetailsView.CategoryFontStyle"))
						.Text(Name)
					]
				]
			];
	}

	FMargin DetailNamePadding(float Indent)
	{
		return FMargin(20.0f + Indent, 0.0f, 10.0f, 0.0f);
	}

	TSharedRef<SWidget> MakeDetailRow(const TSharedRef<SWidget>& Content, float Indent)
	{
		return SNew(SBorder)
			.BorderImage(FAppStyle::Get().GetBrush("DetailsView.GridLine"))
			.Padding(FMargin(0.0f, 0.0f, 0.0f, 1.0f))
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::Get().GetBrush("DetailsView.CategoryMiddle"))
				.BorderBackgroundColor(FStyleColors::Panel)
				.Padding(DetailNamePadding(Indent))
				[
					SNew(SBox)
					.MinDesiredHeight(DetailRowHeight)
					.VAlign(VAlign_Center)
					[
						Content
					]
				]
			];
	}
}
