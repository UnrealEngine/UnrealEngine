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
	class IAudioDataRangeReceiver;

	template <typename T>
	class TAudioThreadSafeDataRangeReceiver;

	template <typename T>
	class TAudioThreadSafeDataReceiver;

	struct FAudioToolkitViewRequest;

	/*
	* Provider of a ranged-value data product of type T.
	* Fans the product out to any number of registered receivers.
	*/
	template <typename T>
	class IAudioDataRangeProvider : public IAudioDataProviderHandle
	{
	public:
		// IAudioDataProviderHandle interface overrides
		virtual FName GetDataTypeId() const override { return TAudioDataTypeId<T>::Get(); }
		virtual EAudioDataProviderKind GetProviderKind() const override final { return EAudioDataProviderKind::Range; }

		// Registers a receiver to view the provider's windows, delivered inline on the provider's thread.
		// Receiver will not have any range control and will be delivered the full range from the provider.
		virtual void AddReceiver(const TSharedRef<IAudioDataReceiver<T>>& InReceiver) = 0;

		// Registers a receiver for deferred delivery.
		// The provider publishes into the receiver's inbox, and the receiver applies it from its own thread via ReadLatestFromInbox.
		// No range control, full range.
		virtual void AddCrossThreadReceiver(const TSharedRef<TAudioThreadSafeDataReceiver<T>>& InReceiver) = 0;

		// Registers a range-aware receiver, delivered inline on the provider's thread, viewing InViewRequest.
		// The provider auto-subscribes to the receiver's view-request change delegate.
		virtual void AddRangeReceiver(const TSharedRef<IAudioDataRangeReceiver<T>>& InReceiver, const FAudioToolkitViewRequest& InViewRequest) = 0;

		// Registers a range-aware receiver for deferred delivery into its inbox, viewing InViewRequest.
		// The provider auto-subscribes to the receiver's view-request change delegate.
		virtual void AddCrossThreadRangeReceiver(const TSharedRef<TAudioThreadSafeDataRangeReceiver<T>>& InReceiver, const FAudioToolkitViewRequest& InViewRequest) = 0;

		// Registers a stream receiver, delivered inline on the provider's thread: only the samples new in each delivery
		// pass. Each sample arrives once and in order; a pass with nothing new delivers nothing. For receivers that keep
		// state across deliveries. An empty product means the stream started over or ended; a window resize is not a
		// reset. The view is valid only during SetData.
		virtual void AddStreamReceiver(const TSharedRef<IAudioDataReceiver<T>>& InReceiver) = 0;

		// Registers a stream receiver for deferred delivery into its inbox: each sample arrives once and in order, and a reader that
		// falls behind the inbox's backlog gets a reset, never a gap. The stream opens with an empty view, and a reset is reported
		// on its own: the samples stored after it arrive at the following ReadLatestFromInbox. The view is valid until the next
		// read. The inbox must not be resize-locked; a locked one ensures, and its registration is removed at the next pass.
		virtual void AddCrossThreadStreamReceiver(const TSharedRef<TAudioThreadSafeDataReceiver<T>>& InReceiver) = 0;

		// Removes a receiver registered through any of the add overloads.
		// Range overloads unbind their view-request delegates in this call.
		// Applied when the provider's next outermost delivery pass starts, so deliveries may still arrive after this returns,
		// including from a pass that a receiver's SetData starts.
		virtual void RemoveReceiver(const TSharedRef<IAudioDataReceiver<T>>& InReceiver) = 0;

		// Returns the most recently produced window; the type's default before the first delivery.
		// Not thread-safe - must be called from the provider's delivery thread.
		virtual const T& GetLatestData() const = 0;
	};
}
