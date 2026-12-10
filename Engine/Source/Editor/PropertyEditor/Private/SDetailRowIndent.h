// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Styling/SlateColor.h"
#include "Types/SlateStructs.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SDetailTableRowBase;
class SHorizontalBox;

class SDetailRowIndent;

template <>
struct TWidgetTypeTraits<SDetailRowIndent>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

class SDetailRowIndent : public SCompoundWidget
{
	SLATE_DECLARE_WIDGET(SDetailRowIndent, SCompoundWidget)

public:
	SLATE_BEGIN_ARGS(SDetailRowIndent) {}
	SLATE_END_ARGS()

	SDetailRowIndent();

	void Construct(const FArguments& InArgs, TSharedRef<SDetailTableRowBase> DetailsRow);

private:
	int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	FOptionalSize GetIndentWidth() const;
	FSlateColor GetRowBackgroundColor(int32 IndentLevel) const;
	bool IsRowHovered() const;

private:
	TWeakPtr<SDetailTableRowBase> Row;

	/** Polls the owning row's hover state so the background is repainted when it changes. */
	TSlateAttribute<bool> RowHoveredAttribute;
};
