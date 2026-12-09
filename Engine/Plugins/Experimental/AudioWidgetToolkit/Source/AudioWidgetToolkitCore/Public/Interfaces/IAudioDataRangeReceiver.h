// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"
#include "Interfaces/IAudioDataReceiver.h"

namespace UE::Audio::WidgetToolkit
{
	// An interval over a provider's data, in the provider's domain units.
	struct FAudioToolkitViewRange
	{
		bool operator==(const FAudioToolkitViewRange&) const = default;
		double Length() const { return Max - Min; }

		double Min = 0.0;
		double Max = 0.0;
	};

	// A receiver's view request: the range it currently wants, and the maximum range it can want.
	// MaxViewRange lets a capturing provider size its retention once instead of on every view change.
	struct FAudioToolkitViewRequest
	{
		FAudioToolkitViewRange ViewRange;
		FAudioToolkitViewRange MaxViewRange;
	};

	/**
	 * A range-aware receiver: a pure sink whose view request is passed to the provider at registration and re-announced through the OnViewRequestChanged delegate when it changes.
	 * Range registrations (AddRangeReceiver/AddCrossThreadRangeReceiver) auto-subscribe the delegate and deliver the receiver its requested sub-range; plain registrations ignore the request and deliver the full captured window.
	 *
	 * The delegate is thread-safe so a provider may bind and unbind it from any wiring thread while the receiver broadcasts request changes on its own thread.
	 */
	template <typename T>
	class IAudioDataRangeReceiver : public IAudioDataReceiver<T>
	{
	public:
		// Broadcast with the receiver's current request whenever it changes; may cause the provider to resize its capture buffer.
		DECLARE_TS_MULTICAST_DELEGATE_OneParam(FOnViewRequestChanged, const FAudioToolkitViewRequest&);

		// Delegate fired after the view request changes.
		virtual FOnViewRequestChanged& OnViewRequestChanged() = 0;
	};
}
