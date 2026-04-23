// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaMemory.h"
#include <functional>

namespace uba
{
	template<class T> using Function = std::function<T>;


	template <typename FunctionType>
	class FunctionWithContext;

	template <typename ReturnType, typename... ArgTypes>
	class FunctionWithContext<ReturnType (ArgTypes...)>
	{
	public:
		using FunctionType = ReturnType (void*, ArgTypes...);

		template <typename CallableType>
		inline FunctionWithContext(CallableType&& callable UBA_LIFETIMEBOUND)
			requires (!std::is_same_v<std::decay_t<CallableType>, FunctionWithContext>) &&
		std::is_invocable_r_v<ReturnType, std::decay_t<CallableType>, ArgTypes...>
			: function(&Call<std::decay_t<CallableType>>)
			, context(&callable)
		{
		}

		template <typename CallableType>
		inline FunctionWithContext& operator=(CallableType&& callable UBA_LIFETIMEBOUND)
			requires (!std::is_same_v<std::decay_t<CallableType>, FunctionWithContext>) &&
		std::is_invocable_r_v<ReturnType, std::decay_t<CallableType>, ArgTypes...>
		{
			function = &Call<std::decay_t<CallableType>>;
			context = &callable;
			return *this;
		}

		inline explicit FunctionWithContext(FunctionType* inFunction, void* inContext)
			: function(inFunction)
			, context(inContext)
		{
		}

		inline constexpr FunctionWithContext(decltype(nullptr))
		{
		}

		inline explicit operator bool() const
		{
			return !!function;
		}

		inline ReturnType operator()(ArgTypes... args) const
		{
			return function(context, (ArgTypes&&)args...);
		}

		inline FunctionType* GetFunction() const
		{
			return function;
		}

		inline void* GetContext() const
		{
			return context;
		}

	private:
		template <typename CallableType>
		static ReturnType Call(void* callable, ArgTypes... args)
		{
			return std::invoke(*(CallableType*)callable, (ArgTypes&&)args...);
		}

		FunctionType* function = nullptr;
		void* context = nullptr;
	};
}
