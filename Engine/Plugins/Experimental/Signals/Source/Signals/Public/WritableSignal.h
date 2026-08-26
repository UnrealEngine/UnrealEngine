// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "TSignal.h"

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

	/** Initializes the signal with the default value of the wrapped type. */
	TWritableSignal()
		: TSignal<ObjectType>()
	{
	}

	/** Initializes the signal via a compatible value. */
	template<typename OtherType>
	TWritableSignal(const OtherType& InInitialValue)
		: TSignal<ObjectType>(static_cast<ObjectType>(InInitialValue))
	{
	}

	/** Initializes the signal via a default value. */
	TWritableSignal(ObjectType&& InInitialValue)
		: TSignal<ObjectType>(MoveTemp(InInitialValue))
	{
	}

	/** Set the value of the signal via a compatible type. */
	template<typename OtherType>
	void Set(const OtherType& InNewValue)
	{
		TSignal<ObjectType>::SetValue(ObjectType(InNewValue));
	}

	/** Set the value of the signal. */
	void Set(ObjectType&& InNewValue)
	{
		TSignal<ObjectType>::SetValue(MoveTemp(InNewValue));
	}

};

/** A convenience function for creating a signal pointer with the given initial value. */
template<typename ValueType>
TWritableSignal<ValueType>::FPtr Writable(ValueType InValue)
{
	return MakeShared<TWritableSignal<ValueType>>(InValue);
}

}