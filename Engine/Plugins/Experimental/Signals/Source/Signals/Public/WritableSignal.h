// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TSignal.h"

#include <type_traits>

namespace UE::Signals
{

/**
 * A signal that provides a value that can be changed. 
 */
template<typename ObjectType>
class TWritableSignal : public TSignal<ObjectType>
{
public:
	using FPtr = TSharedPtr<TWritableSignal<ObjectType>>;
	using FValue = typename TSignal<ObjectType>::FValue;

private:
	/**
	 * Values may be converted explicitly, but pointers must convert implicitly.
	 * Otherwise, the casts below would allow casting away const, unchecked downcasts, and reinterpreting unrelated pointers.
	 */
	template<typename OtherType>
	static constexpr bool TIsCompatible_V = !std::is_pointer_v<FValue> || std::is_convertible_v<const OtherType&, FValue>;

public:

	/** Initializes the signal with the default value of the wrapped type. */
	TWritableSignal()
		: TSignal<ObjectType>()
	{
	}

	/** Initializes the signal via a compatible value. */
	template<typename OtherType> requires TIsCompatible_V<OtherType>
	TWritableSignal(const OtherType& InInitialValue)
		: TSignal<ObjectType>(static_cast<FValue>(InInitialValue))
	{
	}

	/** Initializes the signal via a default value. */
	TWritableSignal(FValue&& InInitialValue)
		: TSignal<ObjectType>(MoveTemp(InInitialValue))
	{
	}

	/** Set the value of the signal via a compatible type. */
	template<typename OtherType> requires TIsCompatible_V<OtherType>
	void Set(const OtherType& InNewValue)
	{
		TSignal<ObjectType>::SetValue(FValue(InNewValue));
	}

	/** Set the value of the signal. */
	void Set(FValue&& InNewValue)
	{
		TSignal<ObjectType>::SetValue(MoveTemp(InNewValue));
	}

};

/**
 * A convenience function for creating a signal pointer with the given initial value.
 * UObject and IInterface pointers create a signal of the pointee type, e.g. Writable(UFoo*) returns a TWritableSignal<UFoo>.
 */
template<typename ValueType>
TWritableSignal<TSignalObjectType_T<ValueType>>::FPtr Writable(ValueType InValue)
{
	return MakeShared<TWritableSignal<TSignalObjectType_T<ValueType>>>(InValue);
}

}