// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/TVariant.h"
#include "Templates/SharedPointer.h"
#include "UObject/Interface.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include <type_traits>

namespace UE::PixelStreaming2
{
	template <typename T>
	class TObserverVariant
	{
	public:
		TObserverVariant() = default;

		TObserverVariant(TVariant<TYPE_OF_NULLPTR, TWeakPtr<T>, TWeakObjectPtr<T>> ObserverVariant)
			: ObserverVariant(ObserverVariant)
		{
		}

		T* operator->() const
		{
			switch (ObserverVariant.GetIndex())
			{
				case TVariant<TYPE_OF_NULLPTR, TWeakPtr<T>, TWeakObjectPtr<T>>::template IndexOfType<TWeakPtr<T>>():
				{
					if (TSharedPtr<T> PinnedUserObserver = ObserverVariant.template Get<TWeakPtr<T>>().Pin())
					{
						return PinnedUserObserver.Get();
					}
					break;
				}
				case TVariant<TYPE_OF_NULLPTR, TWeakPtr<T>, TWeakObjectPtr<T>>::template IndexOfType<TWeakObjectPtr<T>>():
				{
					TWeakObjectPtr<T> WeakObserver = ObserverVariant.template Get<TWeakObjectPtr<T>>();
					if (WeakObserver.IsValid())
					{
						return Cast<T>(WeakObserver.Get());
					}
					break;
				}
				default:
					checkNoEntry();
			}

			return nullptr;
		}

		operator bool() const
		{
			switch (ObserverVariant.GetIndex())
			{
				case TVariant<TYPE_OF_NULLPTR, TWeakPtr<T>, TWeakObjectPtr<T>>::template IndexOfType<TWeakPtr<T>>():
				{
					return ObserverVariant.template Get<TWeakPtr<T>>().IsValid();
				}
				case TVariant<TYPE_OF_NULLPTR, TWeakPtr<T>, TWeakObjectPtr<T>>::template IndexOfType<TWeakObjectPtr<T>>():
				{
					return ObserverVariant.template Get<TWeakObjectPtr<T>>().IsValid();
				}
				default:
					checkNoEntry();
			}
			return false;
		}

	private:
		TVariant<TYPE_OF_NULLPTR, TWeakPtr<T>, TWeakObjectPtr<T>> ObserverVariant;
	};

	template <typename T>
	inline TObserverVariant<T> TObserver(TWeakPtr<T> WeakObserver)
	{
		return TObserverVariant<T>(TVariant<TYPE_OF_NULLPTR, TWeakPtr<T>, TWeakObjectPtr<T>>(TInPlaceType<TWeakPtr<T>>(), WeakObserver));
	}

	template <typename T>
	inline TObserverVariant<T> TObserver(TWeakObjectPtr<T> WeakObserver)
	{
		return TObserverVariant<T>(TVariant<TYPE_OF_NULLPTR, TWeakPtr<T>, TWeakObjectPtr<T>>(TInPlaceType<TWeakObjectPtr<T>>(), WeakObserver));
	}
} // namespace UE::PixelStreaming2