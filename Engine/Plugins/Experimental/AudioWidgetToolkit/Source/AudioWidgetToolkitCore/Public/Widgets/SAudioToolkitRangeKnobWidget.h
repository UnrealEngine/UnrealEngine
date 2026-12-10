// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Color.h"
#include "Math/Vector2D.h"
#include "Misc/Attribute.h"
#include "Misc/Optional.h"
#include "Settings/AudioToolkitFillPainterSettings.h"
#include "Widgets/SAudioToolkitKnobWidget.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

namespace UE::Audio::WidgetToolkit
{
	/**
	 * A knob that also marks a span of its arc, such as the range a modulation or a randomization can move the value
	 * across, as a band as thick as the track, outside it and clear of both edges' feather. If the dial leaves too little
	 * room outside the track, then the band covers the track itself. The band draws over the dial the knob paints.
	 * Everything else is the knob's (see SAudioToolkitKnobWidget), set through KnobArgs.
	 */
	class SAudioToolkitRangeKnobWidget : public SAudioToolkitKnobWidget
	{
	public:
		SLATE_BEGIN_ARGS(SAudioToolkitRangeKnobWidget)
		{}
			// The knob's own arguments. Its SWidget arguments, such as IsEnabled and ToolTipText, go on this widget's
			// instead, since only these reach the widget SNew makes.
			SLATE_ARGUMENT(SAudioToolkitKnobWidget::FArguments, KnobArgs)

			// The span in normalized values (X its start, Y its end), drawn in RangeIndicatorColor. Unset, or a span of no
			// length, draws none.
			SLATE_ATTRIBUTE(TOptional<FVector2f>, RangeIndicator)
			SLATE_ATTRIBUTE(FLinearColor, RangeIndicatorColor)
		SLATE_END_ARGS()

		UE_API void Construct(const FArguments& InArgs);

	protected:
		// SWidget interface overrides
		UE_API virtual int32 OnPaint(const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry, const FSlateRect& InCullingRect, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bInParentEnabled) const override;
		UE_API virtual bool ComputeVolatility() const override;

	private:
		// The span of the arc to mark, and the solid fill it paints with.
		TAttribute<TOptional<FVector2f>> RangeIndicator;
		FAudioToolkitFillPainterSettingsSlate RangeIndicatorFill;
	};
}

#undef UE_API
