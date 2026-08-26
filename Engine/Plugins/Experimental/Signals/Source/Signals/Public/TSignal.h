// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

/**
 * Would have preferred that this file was `Signal.h`, but that collides with a Mac-specific file with the same name.
 * This is unfortunate, but `TSignal.h` seems somewhat better than `UnrealSignal.h`.
 * Either way, this is experimental code and changed relatively easily.
 */

#include "BaseSignal.h"

#include "Templates/Identity.h"
#include "Misc/Attribute.h"

namespace UE::Signals
{

template<typename ObjectType>
class TSignal : public FBaseSignal
{

public:
	// TSignal<Foo>::Ptr is perhaps better than TSharedPtr<TSignal<Foo>>
	using FPtr = TSharedPtr<TSignal<ObjectType>>;
	using FValue = ObjectType;

	/** Retrieve the value stored by this signal. */
	const ObjectType& Get()
	{
		OnValueGet();
		return Value;
	}

	/**
	 * Create a TAttribute bound to this signal's value.
	 * The attribute uses a weak reference to this signal. Use when this signal is owned elsewhere.
	 */
	TAttribute<ObjectType> ToAttribute()
	{
		return TAttribute<ObjectType>::CreateSP(this, &TSignal::GetValueCopy);
	}

	/**
	 * Create a TAttribute bound to this signal's value.
	 * The attribute uses a _strong_ reference that will keep the signal alive. Use when this signal does not have an owner.
	 */
	TAttribute<ObjectType> ToStrongAttribute()
	{
		return TAttribute<ObjectType>::CreateLambda([Signal = SharedThis(this)]
		{
			return Signal->Get();
		});
	}

protected:

	TSignal()
		: FBaseSignal()
		, Value()
	{
	}

	TSignal(const ObjectType& InInitialValue)
		: FBaseSignal()
		, Value(InInitialValue)
	{
	}

	TSignal(ObjectType&& InInitialValue)
		: FBaseSignal()
		, Value(MoveTemp(InInitialValue))
	{
	}

	template<bool bSendChangeMessage = true>
	void SetValue(ObjectType&& InNewValue)
	{
		Value = MoveTemp(InNewValue);
		if constexpr (bSendChangeMessage)
		{
			SendChangeMessage();
		}
	}

	/**
	 * This allows for easy compatability with `TAttribute::FGetter`
	 * TAttributes expect _const_ delegates.
	 */
	ObjectType GetValueCopy() const
	{
		// Get is non-const, as the TComputed system needs to store a catch on get 
		// and the automatic dependency tracking requires non-const pointers. 
		return const_cast<TSignal*>(this)->Get();
	}
	
private:
	ObjectType Value;
};

}
