// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Interfaces/IAudioDataProviderHandle.h"
#include "Templates/SharedPointer.h"

namespace UE::Audio::WidgetToolkit
{
	template <typename T>
	class IAudioDataReceiver;

	template <typename T>
	class TAudioThreadSafeDataReceiver;

	/*
	* Provider of a single-value data product of type T.
	* Fans the product out to any number of registered receivers.
	*/
	template <typename T>
	class IAudioDataValueProvider : public IAudioDataProviderHandle
	{
	public:
		// IAudioDataProviderHandle interface overrides
		virtual FName GetDataTypeId() const override { return TAudioDataTypeId<T>::Get(); }
		virtual EAudioDataProviderKind GetProviderKind() const override final { return EAudioDataProviderKind::Value; }

		// Registers a receiver to view the provider's product, delivered inline on the provider's thread.
		virtual void AddReceiver(const TSharedRef<IAudioDataReceiver<T>>& InReceiver) = 0;

		// Registers a receiver for deferred delivery.
		// The provider publishes into the receiver's inbox, and the receiver applies it from its own thread via ReadLatestFromInbox.
		virtual void AddCrossThreadReceiver(const TSharedRef<TAudioThreadSafeDataReceiver<T>>& InReceiver) = 0;

		// Removes a previously-registered receiver.
		// Applied when the provider's next outermost delivery pass starts, so deliveries may still arrive after this returns,
		// including from a pass that a receiver's SetData starts.
		virtual void RemoveReceiver(const TSharedRef<IAudioDataReceiver<T>>& InReceiver) = 0;

		// Returns the most recently produced product; the type's default before the first delivery.
		// Not thread-safe - must be called from the provider's delivery thread.
		virtual const T& GetLatestData() const = 0;
	};
}
