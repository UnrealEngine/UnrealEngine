// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataProviders/AudioToolkitDataChannel.h"
#include "Interfaces/IAudioDataReceiver.h"

#include <type_traits>

namespace UE::Audio::WidgetToolkit
{
	template <typename T>
	class IAudioDataRangeReceiver;

	// The two plain receiver interfaces an inbox may extend; the thread-safe leaves are exactly those extensions.
	template <typename BaseInterfaceType, typename DataType>
	concept CAudioDataReceiverInterface =
		std::is_same_v<BaseInterfaceType, IAudioDataReceiver<DataType>> ||
		std::is_same_v<BaseInterfaceType, IAudioDataRangeReceiver<DataType>>;

	/**
	 * Adds the cross-thread inbox to a receiver interface.
	 * Shared by the value and range thread-safe receiver leaves so the channel machinery has a single implementation.
	 */
	template <typename BaseInterfaceType, typename DataType>
		requires CAudioDataReceiverInterface<BaseInterfaceType, DataType>
	class TAudioThreadSafeReceiverMixin : public BaseInterfaceType
	{
	public:
		// Read the latest data stored in the Inbox by a deferred provider.
		// Returns whether new data was read and applied; a queued inbox holds more until this returns false.
		bool ReadLatestFromInbox()
		{
			DataType Data;
			if (!Inbox.ReadLatestData(Data))
			{
				return false;
			}

			this->SetData(Data);

			return true;
		}

		// Provider-facing. At most one deferred provider may write to this.
		TAudioDataChannel<DataType>& GetInbox() { return Inbox; }

	private:
		TAudioDataChannel<DataType> Inbox;
	};

	/**
	 * A receiver that can consume a provider's product from another thread.
	 * Register through AddCrossThreadReceiver for deferred delivery, or AddReceiver for inline (same thread) delivery.
	 * When deferred, the provider publishes into the inbox, and the receiver applies it from its own thread via ReadLatestFromInbox.
	 * A view product handed to SetData borrows the inbox's own buffer, so it is invalidated by the next ReadLatestFromInbox call.
	 */
	template <typename T>
	class TAudioThreadSafeDataReceiver : public TAudioThreadSafeReceiverMixin<IAudioDataReceiver<T>, T>
	{
	};
}
