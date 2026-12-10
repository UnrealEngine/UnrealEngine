// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioMeterWidgetStyle.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AudioMeterWidgetStyle)

const FAudioMeterWidgetStyle& FAudioMeterWidgetStyle::GetDefault()
{
	static FAudioMeterWidgetStyle Default;
	return Default;
}

void FAudioMeterWidgetStyle::GetResources(TArray<const FSlateBrush*>& OutBrushes) const
{
	OutBrushes.Add(&MeterValueImage);
	OutBrushes.Add(&MeterBackgroundImage);
	OutBrushes.Add(&MeterPeakImage);
	OutBrushes.Add(&MeterClippingImage);
}

void FAudioMeterWidgetStyle::UnlinkColors()
{
	MeterValueImage.UnlinkColors();
	MeterBackgroundImage.UnlinkColors();
	MeterPeakImage.UnlinkColors();
	MeterClippingImage.UnlinkColors();
}

const FAudioMeterDefaultColorWidgetStyle& FAudioMeterDefaultColorWidgetStyle::GetDefault()
{
	static const FAudioMeterDefaultColorWidgetStyle Default;
	return Default;
}
