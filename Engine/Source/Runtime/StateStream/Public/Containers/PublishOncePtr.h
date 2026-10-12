// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"
#include "Templates/UniquePtr.h"
#include <atomic>

namespace UE::StateStream::Private
{
	/** Owning pointer filled once and read without a lock. Publish's release store pairs with Get's acquire
	 *  load, so a reader never sees the pointer before the pointee is constructed. */
	template<typename T>
	class TPublishOncePtr
	{
	public:
		TPublishOncePtr() = default;
		TPublishOncePtr(const TPublishOncePtr&) = delete;
		TPublishOncePtr& operator=(const TPublishOncePtr&) = delete;

		~TPublishOncePtr()
		{
			delete Pointer.load(std::memory_order_relaxed);
		}

		T* Get() const
		{
			return Pointer.load(std::memory_order_acquire);
		}

		bool IsValid() const
		{
			return Get() != nullptr;
		}

		explicit operator bool() const
		{
			return IsValid();
		}

		T* operator->() const
		{
			return Get();
		}

		/** Take ownership of Value. Writers must serialize, and the slot must still be empty. */
		void Publish(TUniquePtr<T>&& Value)
		{
			check(Pointer.load(std::memory_order_relaxed) == nullptr);
			Pointer.store(Value.Release(), std::memory_order_release);
		}

		/** Lock-free Publish for racing writers: the first one wins and the others' Value is deleted. Returns the
		 *  published pointer either way. */
		T* PublishOrGet(TUniquePtr<T>&& Value)
		{
			T* Published = nullptr;
			if (Pointer.compare_exchange_strong(Published, Value.Get(), std::memory_order_acq_rel, std::memory_order_acquire))
			{
				return Value.Release();
			}
			return Published;
		}

	private:
		std::atomic<T*> Pointer = nullptr;
	};
}
