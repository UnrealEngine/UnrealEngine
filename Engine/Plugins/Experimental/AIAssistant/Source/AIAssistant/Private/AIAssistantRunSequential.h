// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Future.h"
#include "Containers/Array.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"

namespace UE::AIAssistant
{
	template <typename T> struct TFutureValue;
	template <typename T> struct TFutureValue<TFuture<T>> { using Type = T; };
	template <typename T> using TFutureValue_T = TFutureValue<T>::Type;

	// Runs a series of asynchronous operations sequentially, stopping if any operation fails.
	//
	// Given a list of arguments and a predicate that takes an argument and returns a future,
	// this function will execute the predicate for each argument in order. If any predicate
	// invocation returns an error, the sequence stops and returns the error. The predicate
	// must return a future of TValueOrError<void, T>.
	template <typename FArgument, typename FPredicate>
	auto RunSequential(TArray<FArgument> Arguments, FPredicate Predicate, int32 Index = 0)
		-> TInvokeResult_T<FPredicate, const FArgument&>
	{
		using FPredicateResult = TInvokeResult_T<FPredicate, const FArgument&>;
		using FFutureValueType = TFutureValue_T<FPredicateResult>;

		// Base case: We've processed all arguments successfully.
		if (Index >= Arguments.Num())
		{
			return MakeFulfilledPromise<FFutureValueType>(MakeValue()).GetFuture();
		}

		// Create a promise to unwrap the nested future.
		auto Promise = MakeShared<TPromise<FFutureValueType>>();
		auto ResultFuture = Promise->GetFuture();

		// Execute the predicate for the current argument and chain the next operation.
		Predicate(Arguments[Index]).Next(
			[Promise, Arguments = MoveTemp(Arguments), Predicate=MoveTemp(Predicate), Index](
				FFutureValueType Result) mutable
			{
				if (Result.HasError())
				{
					// If current operation failed, stop recursing and propagate the error.
					Promise->SetValue(MakeError(Result.StealError()));
				}
				else
				{
					// Otherwise, continue with the next item.
					RunSequential(MoveTemp(Arguments), MoveTemp(Predicate), Index + 1).Next(
						[Promise](const FFutureValueType& FinalResult)
						{
							Promise->SetValue(FinalResult);
						});
				}
			});

		return ResultFuture;
	}
}