// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/IntPoint.h"
#include "Templates/SharedPointer.h"

class ISlateViewport;

namespace UE::Audio::WidgetToolkit
{
	/**
	 * Procedural fill content for the widgets with a Procedural fill mode (meter, slider bar, etc.).
	 * An implementation owns its pixel source (typically an FSlateUpdatableTexture) and exposes it as a Slate viewport;
	 * while the mode is engaged the widget drives Update on an active timer and clips the viewport to the fill amount.
	 * Inject one through the widget's SetProceduralFill, or a factory through the meter's SetProceduralFillFactory, which
	 * gives each bar its own; the toolkit ships no built-in implementation.
	 */
	class IAudioToolkitProceduralFill
	{
	public:
		virtual ~IAudioToolkitProceduralFill() = default;

		// Regenerates the fill content for the given pixel size and time, creating resources on first use.
		virtual void Update(FIntPoint InPixelSize, double InTime) = 0;

		// Viewport for FSlateDrawElement::MakeViewport; null until the first successful Update.
		virtual TSharedPtr<const ISlateViewport> GetViewport() const = 0;
	};
}
