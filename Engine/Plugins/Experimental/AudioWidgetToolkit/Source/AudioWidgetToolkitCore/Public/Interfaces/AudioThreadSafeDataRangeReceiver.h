// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/AudioThreadSafeDataReceiver.h"
#include "Interfaces/IAudioDataRangeReceiver.h"

namespace UE::Audio::WidgetToolkit
{
	/**
	 * A range-aware receiver that can consume a provider's windows from another thread.
	 * Register through AddCrossThreadRangeReceiver for deferred delivery, or AddRangeReceiver for inline (same thread) delivery.
	 * When deferred, the provider publishes into the inbox, and the receiver applies it from its own thread via ReadLatestFromInbox.
	 * A view product handed to SetData borrows the inbox's own buffer, so it is invalidated by the next ReadLatestFromInbox call.
	 */
	template <typename T>
	class TAudioThreadSafeDataRangeReceiver : public TAudioThreadSafeReceiverMixin<IAudioDataRangeReceiver<T>, T>
	{
	};
}
