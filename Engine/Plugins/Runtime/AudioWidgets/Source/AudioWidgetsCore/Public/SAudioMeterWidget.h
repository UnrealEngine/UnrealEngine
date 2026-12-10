// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioMeterChannelInfo.h"
#include "AudioMeterDisplayOptions.h"
#include "AudioMeterWidgetStyle.h"
#include "Input/Reply.h"
#include "Math/Color.h"
#include "Misc/Optional.h"
#include "Styling/ISlateStyle.h"
#include "Styling/SlateWidgetStyleAsset.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SLeafWidget.h"

#define UE_API AUDIOWIDGETSCORE_API

class FMenuBuilder;
class FPaintArgs;
class FSlateWindowElementList;
class IMenu;

class SAudioMeterWidgetBase : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAudioMeterWidgetBase){}
	SLATE_END_ARGS()

	virtual TArray<FAudioMeterChannelInfo> GetMeterChannelInfo() const = 0;
	virtual void SetMeterChannelInfo(const TAttribute<TArray<FAudioMeterChannelInfo>>& InMeterChannelInfo) = 0;

	// The active timer registered to refresh the meter channel info
	bool bIsActiveTimerRegistered = false;
};

/**
 * A widget that displays audio channel's levels.
 */
class SAudioMeterWidget : public SAudioMeterWidgetBase
{
public:
	DECLARE_DELEGATE_OneParam(FOnDisplayOptionsChanged, const FAudioMeterDisplayOptions&);

	SLATE_BEGIN_ARGS(SAudioMeterWidget)
		: _Orientation(EOrientation::Orient_Horizontal)
		, _BackgroundColor(FLinearColor::Black)
		, _MeterBackgroundColor(FLinearColor::Gray)
		, _MeterValueColor(FLinearColor::Green)
		, _MeterPeakColor(FLinearColor::Blue)
		, _MeterClippingColor(FLinearColor::Transparent)
		, _MeterScaleColor(FLinearColor::White)
		, _MeterScaleLabelColor(FLinearColor::Gray)
		, _Style(&FAudioMeterWidgetStyle::GetDefault())
		, _bEnableContextMenu(false)
	{
	}

		// The audio meter's orientation
		SLATE_ARGUMENT(EOrientation, Orientation)

		// The color to draw the background in
		SLATE_ATTRIBUTE(FSlateColor, BackgroundColor)

		// The color to draw the meter background in
		SLATE_ATTRIBUTE(FSlateColor, MeterBackgroundColor)

		// The color to draw the meter value in
		SLATE_ATTRIBUTE(FSlateColor, MeterValueColor)

		// The color to draw the meter peak
		SLATE_ATTRIBUTE(FSlateColor, MeterPeakColor)

		// The color to draw the clipping value in
		SLATE_ATTRIBUTE(FSlateColor, MeterClippingColor)

		// The color to draw the scale in
		SLATE_ATTRIBUTE(FSlateColor, MeterScaleColor)

		// The color to draw the scale in
		SLATE_ATTRIBUTE(FSlateColor, MeterScaleLabelColor)

		// The style used to draw the slider
		SLATE_STYLE_ARGUMENT(FAudioMeterWidgetStyle, Style)

		// A value representing the audio meter value
		SLATE_ATTRIBUTE(TArray<FAudioMeterChannelInfo>, MeterChannelInfo)

		// Whether right-clicking the meter opens the display options context menu
		SLATE_ARGUMENT(bool, bEnableContextMenu)

		// Invoked when the display options are changed via the context menu
		SLATE_EVENT(FOnDisplayOptionsChanged, OnDisplayOptionsChanged)

	SLATE_END_ARGS()

	UE_API void Construct(const SAudioMeterWidget::FArguments& InDeclaration);

	UE_API virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	UE_API virtual FVector2D ComputeDesiredSize(float) const override;
	UE_API virtual bool ComputeVolatility() const override;
	UE_API virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	UE_API virtual TArray<FAudioMeterChannelInfo> GetMeterChannelInfo() const override;
	UE_API virtual void SetMeterChannelInfo(const TAttribute<TArray<FAudioMeterChannelInfo>>& InMeterChannelInfo) override;

	UE_API void SetOrientation(EOrientation InOrientation);
	UE_API void SetBackgroundColor(FSlateColor InBackgroundColor);
	UE_API void SetMeterBackgroundColor(FSlateColor InMeterBackgroundColor);
	UE_API void SetMeterValueColor(FSlateColor InMeterValueColor);
	UE_API void SetMeterPeakColor(FSlateColor InMeterPeakColor);
	UE_API void SetMeterClippingColor(FSlateColor InMeterPeakColor);
	UE_API void SetMeterScaleColor(FSlateColor InMeterScaleColor);
	UE_API void SetMeterScaleLabelColor(FSlateColor InMeterScaleLabelColor);

	UE_API FAudioMeterDisplayOptions GetDisplayOptions() const;
	UE_API void SetDisplayOptions(const FAudioMeterDisplayOptions& InDisplayOptions);

	UE_API void SetEnableContextMenu(bool bInEnableContextMenu);
	UE_API void SetOnDisplayOptionsChanged(const FOnDisplayOptionsChanged& InOnDisplayOptionsChanged);

	// Appends the Min dB and Max dB menu entries, cross-clamped to keep Min below Max
	static UE_API void AddValueRangeDbMenuEntries(FMenuBuilder& InMenuBuilder, const TAttribute<FAudioMeterDisplayOptions>& InDisplayOptions, const FOnDisplayOptionsChanged& InOnDisplayOptionsPreviewed, const FOnDisplayOptionsChanged& InOnDisplayOptionsCommitted);

	UE_API float GetScaleHeight() const;

protected:
	const FAudioMeterWidgetStyle* Style = nullptr;

	// Audio meter's orientation
	EOrientation Orientation = EOrientation::Orient_Vertical;

	// Colors
	TAttribute<FSlateColor> BackgroundColor;
	TAttribute<FSlateColor> MeterBackgroundColor;
	TAttribute<FSlateColor> MeterValueColor;
	TAttribute<FSlateColor> MeterPeakColor;
	TAttribute<FSlateColor> MeterClippingColor;
	TAttribute<FSlateColor> MeterScaleColor;
	TAttribute<FSlateColor> MeterScaleLabelColor;

	TAttribute<TArray<FAudioMeterChannelInfo>> MeterChannelInfoAttribute;

private:
	static TSharedRef<SWidget> MakeDisplayOptionsMenuWidget(EOrientation InOrientation, const TAttribute<FAudioMeterDisplayOptions>& InDisplayOptions, const FOnDisplayOptionsChanged& InOnDisplayOptionsPreviewed, const FOnDisplayOptionsChanged& InOnDisplayOptionsCommitted);

	TSharedRef<SWidget> MakeContextMenuWidget();

	void HandleOnContextMenuDismissed(TSharedRef<IMenu> InMenu);

	// When set, overrides the style-derived display options for painting and desired size
	TOptional<FAudioMeterDisplayOptions> DisplayOptionsOverride;

	// Committed options snapshot while the context menu is open; re-applied on dismiss to revert uncommitted previews
	TOptional<FAudioMeterDisplayOptions> MenuCommittedDisplayOptions;

	// Whether right-clicking the meter opens the display options context menu
	bool bEnableContextMenu = false;

	FOnDisplayOptionsChanged OnDisplayOptionsChanged;
};

#undef UE_API
