// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <type_traits>

#include "Async/Async.h"
#include "Async/Future.h"
#include "Templates/Function.h"
#include "Templates/UnrealTemplate.h"

namespace UE::ToolsetRegistry::Internal
{
	// Run a function on the main thread as soon as possible.
	template<typename CallableT>
	inline auto RunOnMainThread(CallableT&& Callable) -> 
		TFuture<decltype(Forward<CallableT>(Callable)())>
	{
		if (IsInGameThread())
		{
			if constexpr (std::is_void_v<decltype(Forward<CallableT>(Callable)())>)
			{
				Callable();
				return MakeFulfilledPromise<void>().GetFuture();
			}
			else
			{
				return MakeFulfilledPromise<
					decltype(Forward<CallableT>(Callable)())>(Callable()).GetFuture();
			}
		}
		else
		{
			return Async(EAsyncExecution::TaskGraphMainThread, Forward<CallableT>(Callable));
		}
	}
}