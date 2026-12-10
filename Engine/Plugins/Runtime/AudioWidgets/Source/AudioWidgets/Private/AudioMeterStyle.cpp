// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioMeterStyle.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AudioMeterStyle)

const FAudioMeterStyle& FAudioMeterStyle::GetDefault()
{
	static FAudioMeterStyle Default;
	return Default;
}

void FAudioMeterStyle::GetResources(TArray<const FSlateBrush*>& OutBrushes) const
{
	FAudioMeterWidgetStyle::GetResources(OutBrushes);
}
