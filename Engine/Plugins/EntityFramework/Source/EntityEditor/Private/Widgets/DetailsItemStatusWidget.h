//  Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Framework/SlateDelegates.h"
#include "Overrides/PropertyStateChangeMonitor.h"
#include "Widgets/SCompoundWidget.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Styling/StyleColors.h"
#include "Textures/SlateIcon.h"

class SImage;
class FPropertyStateChangeMonitor;

struct FDetailsItemStatusWidgetStyle
{
	const FSlateBrush* Icon = nullptr;
	const FSlateBrush* HoveredIcon = nullptr;
	FText Tooltip;
	FSlateColor Color = FStyleColors::White;
	FSlateColor HoveredColor = FStyleColors::White;

	FSlateIcon SlateIcon;
};

class SDetailsItemStatusWidget;

DECLARE_DELEGATE_RetVal_OneParam(const FDetailsItemStatusWidgetStyle*, DetailsItemStatusWidgetLookupStyle, const FPropertyStateChangeMonitor::FWatchToken&);

class SDetailsItemStatusWidget : public SCompoundWidget
{
	SLATE_DECLARE_WIDGET(SDetailsItemStatusWidget, SCompoundWidget)
public:
	SLATE_BEGIN_ARGS( SDetailsItemStatusWidget ){}
		// Will be called when widget is invalidated for paint to get the new style parameters of the widget
		SLATE_EVENT(DetailsItemStatusWidgetLookupStyle, LookupStyle)
	SLATE_END_ARGS()
public:
	SDetailsItemStatusWidget();
	virtual ~SDetailsItemStatusWidget() override;
	void Construct(
		const FArguments& InArgs,
		const FDetailsItemStatusWidgetStyle& DefaultStyle,
		FPropertyStateChangeMonitor::FWatchToken&& WatchToken,
		const FOnGetContent& InOnGetMenuContent);

	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;
	
	void QueueRepaint();

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	FReply HandleClick();
	
	/**
	 * Style used for the button.
	 * Note that it is never null but does change
	 */
	const FDetailsItemStatusWidgetStyle* WidgetStyle;
	TSharedPtr<SImage> Image;
	TSlateAttribute<uint64> ChangeId;
	FPropertyStateChangeMonitor::FWatchToken WatchToken;
	
	FOnGetContent OnGetMenuContent;
	DetailsItemStatusWidgetLookupStyle LookupStyle;
	const FDetailsItemStatusWidgetStyle* DefaultWidgetStyle;
};
