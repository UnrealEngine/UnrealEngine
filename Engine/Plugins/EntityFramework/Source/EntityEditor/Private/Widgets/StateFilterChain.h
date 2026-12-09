// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include <initializer_list>

#include "Containers/Array.h"
#include "Containers/ArrayView.h"

/**
 * Utility that an array of filters will match them against a given state and return the first matched filter
 * The returned value will be fetched from the array of Results at the same index as the filter.
 * If nothing matches, then the utility will return the given default value
 *
 * @FilterType - Must declare the StateType that it filters against
 */
template<typename FilterType, typename ResultType>
class TStateFilterChain
{
public:
	using StateType = typename FilterType::StateType;
	struct Pair
	{
		FilterType Filter;
		ResultType Result;
	};
		
	explicit TStateFilterChain(const ResultType& InDefaultResult);

	TStateFilterChain(const ResultType& InDefaultStyle, std::initializer_list<Pair> InitList);

	TStateFilterChain(const ResultType& InDefaultResult, TConstArrayView<FilterType> InFilters, TConstArrayView<ResultType> InResults);

	const ResultType& Match(const StateType& State) const;

private:
	// Takes a state and an array of filters and will return the index in the filters that match or INDEX_NONE if none match
	static int32 MatchFilters(const StateType& State, const TArrayView<const FilterType> Filters);

	ResultType DefaultResult;
	TArray<FilterType> Filters;
	TArray<ResultType> Results;
};

template <typename FilterType, typename ResultType>
TStateFilterChain<FilterType, ResultType>::TStateFilterChain(const ResultType& InDefaultResult)
	: DefaultResult(InDefaultResult)
{}

template <typename FilterType, typename ResultType>
TStateFilterChain<FilterType, ResultType>::TStateFilterChain(const ResultType& InDefaultStyle, std::initializer_list<Pair> InitList)
	: DefaultResult(InDefaultStyle)
{
	Filters.Reserve(InitList.size());
	Results.Reserve(InitList.size());
	
	for (const Pair& Entry : InitList)
	{
		Filters.Emplace(Entry.Filter);
		Results.Emplace(Entry.Result);
	}
}

template <typename FilterType, typename ResultType>
TStateFilterChain<FilterType, ResultType>::TStateFilterChain(const ResultType& InDefaultResult, TConstArrayView<FilterType, int> InFilters, TConstArrayView<ResultType, int> InResults)
	: DefaultResult(InDefaultResult)
	, Filters(InFilters)
	, Results(InResults)
{
	check(Filters.Num() == Results.Num());
}

template <typename FilterType, typename ResultType>
const ResultType& TStateFilterChain<FilterType, ResultType>::Match(const StateType& State) const
{
	int32 Index = MatchFilters(State, MakeArrayView(Filters));
	if (Index != INDEX_NONE)
	{
		return Results[Index];
	}
		
	return DefaultResult;
}

template <typename FilterType, typename ResultType>
int32 TStateFilterChain<FilterType, ResultType>::MatchFilters(const StateType& State, const TArrayView<const FilterType> Filters)
{
	for (int32 Index = 0, End = Filters.Num(); Index < End; ++Index)
	{
		if (MatchFilter(State, Filters[Index]))
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

