// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * Would have preferred that this file was `Signal.h`, but that collides with a Mac-specific file with the same name.
 * This is unfortunate, but `TSignal.h` seems somewhat better than `UnrealSignal.h`.
 * Either way, this is experimental code and changed relatively easily.
 */

#include "BaseSignal.h"

#include "Concepts/UObject.h"
#include "Templates/Identity.h"
#include "Misc/Attribute.h"
#include "UObject/Interface.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakInterfacePtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include <type_traits>

namespace UE::Signals
{

namespace Private
{
	/**
	 * An IInterface's generated body declares its UInterface as UClassType.
	 * @remark This deliberately avoids TIsIInterface, which evaluates UClassType::StaticClassFlags inside a SFINAE array bound.
	 * The compiler handles that, but IDE analyzers (e.g. Rider) evaluate it as false and report errors on IInterface signals.
	 */
	template<typename ObjectType>
	concept CIInterface = !UE::CUObject<ObjectType>
		&& requires { typename ObjectType::UClassType; }
		&& std::is_base_of_v<UInterface, typename ObjectType::UClassType>;

	template<typename ObjectType>
	inline constexpr bool TIsIInterface_V = CIInterface<ObjectType>;

	/**
	 * UE::CUObject hard-errors on incomplete types, so completeness must be checked before using it.
	 * @remark A forward-declared type can't be identified as a UObject. This must only gate diagnostics or force an explicit error,
	 * never select different storage, or the same signal type would differ between translation units.
	 */
	template<typename ObjectType>
	concept CComplete = requires { sizeof(ObjectType); };

	/** Non-class pointees such as void or function types are never UObjects, so only class types need to be complete. */
	template<typename ObjectType>
	inline constexpr bool TIsClassifiable_V = CComplete<ObjectType> || !(std::is_class_v<ObjectType> || std::is_union_v<ObjectType>);

	/** Incomplete types are treated as opaque, as there is no way to tell whether they are UObjects or IInterfaces. */
	template<typename ObjectType>
	constexpr bool IsKnownUObjectOrIInterface()
	{
		if constexpr (CComplete<ObjectType>)
		{
			return UE::CUObject<ObjectType> || TIsIInterface_V<ObjectType>;
		}
		else
		{
			return false;
		}
	}
}

/**
 * Describes how a TSignal<ObjectType> stores its value.
 * - FValue:     The type passed to the signal when setting it.
 * - FStorage:   The type the signal holds.
 * - FGetResult: The type returned by Get().
 *
 * By default, values are stored and set by value and returned by const reference.
 */
template<typename ObjectType>
struct TSignalTraits
{
	using FValue = ObjectType;
	using FStorage = ObjectType;
	using FGetResult = const ObjectType&;

	static FGetResult Get(const FStorage& Storage)
	{
		return Storage;
	}
};

/** UObjects are held weakly. TSignal<UFoo> is set with and returns UFoo*, and returns nullptr once the object is invalid. */
template<UE::CUObject ObjectType>
struct TSignalTraits<ObjectType>
{
	using FValue = ObjectType*;
	using FStorage = TWeakObjectPtr<ObjectType>;
	using FGetResult = ObjectType*;

	static FGetResult Get(const FStorage& Storage)
	{
		return Storage.Get();
	}
};

/** IInterfaces are held weakly. TSignal<IFoo> is set with and returns IFoo*, and returns nullptr once the object is invalid. */
template<typename ObjectType> requires Private::TIsIInterface_V<ObjectType>
struct TSignalTraits<ObjectType>
{
	using FValue = ObjectType*;
	using FStorage = TWeakInterfacePtr<ObjectType>;
	using FGetResult = ObjectType*;

	static FGetResult Get(const FStorage& Storage)
	{
		return Storage.Get();
	}
};

/**
 * Raw pointers are stored as-is and returned by value. The signal does not track the pointee's lifetime.
 * Pointers to forward-declared types (e.g. pimpl or opaque handles) are allowed, but can't be checked for being UObjects.
 */
template<typename ObjectType>
struct TSignalTraits<ObjectType*>
{
	static_assert(!Private::IsKnownUObjectOrIInterface<ObjectType>(),
		"Use TSignal<UFoo> rather than TSignal<UFoo*>. Storing raw UObject and IInterface pointers is unsafe.");

	using FValue = ObjectType*;
	using FStorage = ObjectType*;
	using FGetResult = ObjectType*;

	static FGetResult Get(const FStorage& Storage)
	{
		return Storage;
	}
};

/**
 * A TObjectPtr held by a signal is invisible to the GC. It neither keeps the object alive nor is cleared when it is destroyed.
 * Matching on TObjectPtr itself rather than on the pointee keeps this check valid when the pointee is only forward-declared.
 */
template<typename ObjectType>
struct TSignalTraits<TObjectPtr<ObjectType>>
{
	static_assert(sizeof(TObjectPtr<ObjectType>) == 0,
		"Use TSignal<UFoo> rather than TSignal<TObjectPtr<UFoo>>. Storing TObjectPtr outside of a UPROPERTY is unsafe.");

	using FValue = TObjectPtr<ObjectType>;
	using FStorage = TObjectPtr<ObjectType>;
	using FGetResult = const TObjectPtr<ObjectType>&;

	static FGetResult Get(const FStorage& Storage)
	{
		return Storage;
	}
};

/**
 * Maps a value type back to the signal type that uses it, e.g. UFoo* -> UFoo.
 * Used when a signal type is deduced from a value, such as by Writable() and ComputedLambda().
 */
template<typename ValueType>
struct TSignalObjectType
{
	using Type = ValueType;
};

/**
 * Deduction rejects incomplete pointees rather than guessing, as a forward-declared UFoo* would otherwise deduce a raw pointer signal here
 * and a weakly held TSignal<UFoo> wherever UFoo is complete.
 */
template<typename ObjectType>
struct TSignalObjectType<ObjectType*>
{
	static_assert(Private::TIsClassifiable_V<ObjectType>,
		"Can't deduce a signal type from a pointer to an incomplete type. Include its header, or name the signal type explicitly, e.g. MakeShared<TWritableSignal<FOpaque*>>().");

	using Type = std::conditional_t<Private::IsKnownUObjectOrIInterface<ObjectType>(), ObjectType, ObjectType*>;
};

/** Lets Writable(MyObjectPtr) and lambdas returning a UPROPERTY TObjectPtr member deduce a weakly held TSignal<UFoo>. */
template<typename ObjectType>
struct TSignalObjectType<TObjectPtr<ObjectType>>
{
	using Type = ObjectType;
};

/** References and top-level const are removed so that a lambda returning e.g. const TObjectPtr<UFoo>& still maps to UFoo. */
template<typename ValueType>
using TSignalObjectType_T = TSignalObjectType<std::remove_cv_t<std::remove_reference_t<ValueType>>>::Type;

template<typename ObjectType>
class TSignal : public FBaseSignal
{

public:
	// TSignal<Foo>::Ptr is perhaps better than TSharedPtr<TSignal<Foo>>
	using FPtr = TSharedPtr<TSignal<ObjectType>>;
	using FTraits = TSignalTraits<ObjectType>;
	using FValue = FTraits::FValue;
	using FGetResult = FTraits::FGetResult;

	/** Retrieve the value stored by this signal. */
	FGetResult Get()
	{
		OnValueGet();
		return FTraits::Get(Value);
	}

	/**
	 * Create a TAttribute bound to this signal's value.
	 * The attribute uses a weak reference to this signal. Use when this signal is owned elsewhere.
	 */
	TAttribute<FValue> ToAttribute()
	{
		return TAttribute<FValue>::CreateSP(this, &TSignal::GetValueCopy);
	}

	/**
	 * Create a TAttribute bound to this signal's value.
	 * The attribute uses a _strong_ reference that will keep the signal alive. Use when this signal does not have an owner.
	 */
	TAttribute<FValue> ToStrongAttribute()
	{
		return TAttribute<FValue>::CreateLambda([Signal = SharedThis(this)]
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

	TSignal(const FValue& InInitialValue)
		: FBaseSignal()
		, Value(InInitialValue)
	{
	}

	TSignal(FValue&& InInitialValue)
		: FBaseSignal()
		, Value(MoveTemp(InInitialValue))
	{
	}
	
	/** Get the value without triggering the auto-subscription system */
	FGetResult Peek() const
	{
		return FTraits::Get(Value);
	}

	template<bool bSendChangeMessage = true>
	void SetValue(FValue&& InNewValue)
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
	FValue GetValueCopy() const
	{
		// Get is non-const, as the TComputed system needs to store a catch on get
		// and the automatic dependency tracking requires non-const pointers.
		return const_cast<TSignal*>(this)->Get();
	}

private:
	typename FTraits::FStorage Value;
};

}

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0
#include "Templates/PointerIsConvertibleFromTo_DeprecatedIncludeOrder.h"
#endif
