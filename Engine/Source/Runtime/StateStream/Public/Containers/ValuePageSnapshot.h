// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ValuePageView.h"
#include "CoreTypes.h"
#include "Templates/RefCounting.h"

namespace UE::StateStream::Private
{

/** A value page's values that stay from tick to tick, its entities' in entity order, exactly as many as it holds. Shared by
 *  count between the producer, its ticks and the consumers, on their threads; never written once shared. */
template<typename ValueType>
struct TValuePageData : TRefCountingMixin<TValuePageData<ValueType>>
{
	/** NumValues values, unset when trivially copyable: the maker assigns every value it reads */
	explicit TValuePageData(const int32 NumValues)
	{
		// Exactly NumValues: a first growth would take at least 4, and a big component's base often holds 1
		BaseValues.Empty(NumValues);
		GrowConstructedValues(BaseValues, NumValues);
	}

	TArray<ValueType> BaseValues;
};

/** A value page as of a tick: TickValues (the entities the tick wrote and carried, a view of the tick's values) over its base
 *  (BaseView's values, which may also hold older values of the entities TickValues holds). Together, every value of the
 *  page as of the tick. BaseView points into PageBase, which the snapshot holds a reference on: a read goes to the values at
 *  once. The producer's newest pages, a tick's pages and a consumer's start pages are all snapshots: a base lives as long as
 *  one of them lists it. */
template<typename ValueType>
struct TValuePageSnapshot
{
	TRefCountPtr<TValuePageData<ValueType>> PageBase;
	TValuePageView<ValueType> BaseView;
	TValuePageView<ValueType> TickValues;

	/** The entity's value, null when the page holds none */
	FORCEINLINE const ValueType* FindEntityValue(const int32 LocalEntity) const
	{
		const ValueType* const Written = TickValues.FindEntityValue(LocalEntity);
		return Written ? Written : BaseView.FindEntityValue(LocalEntity);
	}

	/** The entity's value, DefaultValue when the page holds none */
	FORCEINLINE const ValueType& GetEntityValue(const int32 LocalEntity, const ValueType& DefaultValue) const
	{
		const ValueType* const Value = FindEntityValue(LocalEntity);
		return Value ? *Value : DefaultValue;
	}

	/** The entities the page holds a value of */
	FORCEINLINE uint64 GetHeldMask() const
	{
		return BaseView.ViewMask | TickValues.ViewMask;
	}

	/** The values of every entity of the page at their slot, when one view holds them all: else null */
	FORCEINLINE const ValueType* FindWholeValues() const
	{
		return TickValues.ViewMask == AllPageEntities ? TickValues.ViewValues
			: (TickValues.ViewMask == 0 && BaseView.ViewMask == AllPageEntities) ? BaseView.ViewValues : nullptr;
	}
};

} // namespace UE::StateStream::Private
