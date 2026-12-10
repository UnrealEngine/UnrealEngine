// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	// Tooltip has {Type} and {Field} arguments, filled from the row's property state. Read it through GetTooltip.
	bool bTooltipNamesFields = false;
};

namespace DetailsItemStatusWidget::Private
{
	const FDetailsItemStatusWidgetStyle* GetDefaultStyle();
	const FDetailsItemStatusWidgetStyle* MatchObjectState(const FPropertyStateChangeMonitor::FWatchToken& Token);
	const FDetailsItemStatusWidgetStyle* MatchPropertyState(const FPropertyStateChangeMonitor::FWatchToken& Token);

	// The style's tooltip for the watched row, with the type and field names filled in when the style names them.
	FText GetTooltip(const FDetailsItemStatusWidgetStyle& Style, const FPropertyStateChangeMonitor::FWatchToken& Token);
}

class SDetailsItemStatusWidget;

template <>
struct TWidgetTypeTraits<SDetailsItemStatusWidget>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

DECLARE_DELEGATE_RetVal_OneParam(const FDetailsItemStatusWidgetStyle*, DetailsItemStatusWidgetLookupStyle, const FPropertyStateChangeMonitor::FWatchToken&);

class SDetailsItemStatusWidget : public SCompoundWidget
{
	SLATE_DECLARE_WIDGET(SDetailsItemStatusWidget, SCompoundWidget)
public:
	SLATE_BEGIN_ARGS( SDetailsItemStatusWidget ){}
		// Called to get the widget's current style when refreshed (construction, hover, or the deferred refresh timer).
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

private:
	FReply HandleClick();

	/** Applies the current LookupStyle to the child SImage. Called from Construct, the hover handlers, and the deferred refresh timer. */
	void RefreshImageState();

	/** One-shot active timer that runs RefreshImageState after the attribute list is unlocked. */
	EActiveTimerReturnType HandleRefreshTimer(double InCurrentTime, float InDeltaTime);

	/**
	 * Style used for the button.
	 * Note that it is never null but does change
	 */
	const FDetailsItemStatusWidgetStyle* WidgetStyle;
	TSharedPtr<SImage> Image;

	/** Pending one-shot timer that defers RefreshImageState out of the locked OnValueChanged callback. */
	TSharedPtr<FActiveTimerHandle> RefreshTimerHandle;

	TSlateAttribute<uint64> ChangeId;
	FPropertyStateChangeMonitor::FWatchToken WatchToken;
	
	FOnGetContent OnGetMenuContent;
	DetailsItemStatusWidgetLookupStyle LookupStyle;
	const FDetailsItemStatusWidgetStyle* DefaultWidgetStyle;
};
