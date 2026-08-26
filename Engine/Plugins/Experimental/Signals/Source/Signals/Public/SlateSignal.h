// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/InvalidateWidgetReason.h"
#include "Widgets/SWidget.h"
#include "TSignal.h"

#define SLATE_SIGNAL( SignalType, SignalName )\
		UE::Signals::TSignal< SignalType >::FPtr _##SignalName; \
		WidgetArgsType& SignalName( const UE::Signals::TSignal< SignalType >::FPtr& InSignal ) \
		{ \
			_##SignalName = InSignal; \
			return static_cast<WidgetArgsType*>(this)->Me(); \
		} \
		\
		template<typename LambdaType> \
		WidgetArgsType& SignalName##_Computed(LambdaType&& InFunction) \
		{ \
			_##SignalName = ComputedLambda(MoveTemp(InFunction)); \
			return static_cast<WidgetArgsType*>(this)->Me(); \
		} \

namespace UE::Signals
{

/**
 * Provides a TSlateAttribute-like experience for using signals.
 * Use TSlateSignal as a member variable on a widget to track a signal it depends on, a default value, and automatically invalidate the component when the signal fires.
 */
template<typename ValueType, EInvalidateWidgetReason Reason>
class TSlateSignal
{

public:

	TSlateSignal() = default;
	TSlateSignal(const TSlateSignal&) = default;
	TSlateSignal(const ValueType& InValue)
		: DefaultValue(InValue)
	{
	}
	TSlateSignal(ValueType&& InValue)
		: DefaultValue(MoveTemp(InValue))
	{
	}
	
	~TSlateSignal()
	{
		DropSignal();
	}

	using SignalType = TSignal<ValueType>;

	/** Sets the default value of the signal, invalidating the provided widget. */
	void SetDefaultValue(SWidget& Widget, const ValueType& InValue)
	{
		DefaultValue = InValue;
		Widget.Invalidate(Reason);
	}
	
	/** Sets the default value of the signal, invalidating the provided widget. */
	void SetDefaultValue(SWidget& Widget, ValueType&& InValue)
	{
		DefaultValue = MoveTemp(InValue);
		Widget.Invalidate(Reason);
	}

	/** Connects to the provided signal (or clears the signal if nullptr), invalidating the provided widget. */
	void Bind(SWidget& Widget, const SignalType::FPtr& InSignal)
	{
		DropSignal();
		Signal = InSignal;
		
		if (Signal)
		{
			Signal->Subscribe(FCallback::CreateSP(&Widget, &SWidget::Invalidate, Reason));
		}
		Widget.Invalidate(Reason);
	}
	
	/** Gets the current value of the connected signal or the default value if no signal is connected. */
	const ValueType& Get() const
	{
		if (Signal)
		{
			return Signal->Get();
		}
		return DefaultValue;
	}
	
private:
	
	void DropSignal()
	{
		if (Signal)
		{
			Signal->UnsubscribeAll(this);
			Signal.Reset();
		}
	}
	
	ValueType DefaultValue;
	TSignal<ValueType>::FPtr Signal;
};

}
