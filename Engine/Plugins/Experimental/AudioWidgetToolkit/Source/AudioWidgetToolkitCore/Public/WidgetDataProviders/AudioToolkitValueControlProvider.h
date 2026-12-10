// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataProviders/AudioDataProviderBase.h"

namespace UE::Audio::WidgetToolkit
{
	/**
	 * Fans a value control's normalized 0..1 value out to registered receivers (e.g. a meter driven by
	 * a slider or a knob). A transform node driven by its owning widget with no polling of its own, so Start/Stop
	 * are no-ops. Game-thread producer: receivers on other threads must register through the
	 * cross-thread inbox path (see AudioDataProviderBase.h).
	 *
	 * Own this on the persistent side and inject it into the transient Slate widget, which publishes
	 * into it: the UMG wrapper holds one across Slate rebuilds, so receiver registrations survive them.
	 */
	class FAudioToolkitValueControlProvider : public TAudioDataValueProviderBase<float>
	{
	public:
		// IAudioDataProviderHandle interface overrides
		virtual void Start() override {}
		virtual void Stop() override  {}

		// IAudioDataValueProvider interface overrides
		virtual const float& GetLatestData() const override { return LatestValue; }

		// Game thread only. Delivers to every live receiver; callers gate on actual value changes.
		void Publish(float InNormalizedValue)
		{
			LatestValue = InNormalizedValue;

			ForEachLiveReceiver([this](IAudioDataReceiver<float>& InReceiver, const TAudioDataReceiverEntry<float>& InEntry)
			{
				DeliverToReceiver(InReceiver, InEntry, LatestValue);
			});
		}

	private:
		float LatestValue = 0.0f;
	};
}
