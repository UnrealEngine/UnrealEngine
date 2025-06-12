// Copyright Epic Games, Inc. All Rights Reserved.

#include <type_traits>
#include "Elements/Framework/TypedElementQueryCapabilities.h"
#include "Elements/Framework/TypedElementQueryCapabilityForwarder.h"
#include "Elements/Framework/TypedElementQueryContract.h"

namespace UE::Editor::DataStorage::Queries
{
	namespace Private
	{
		template<typename T> concept FunctorType = requires{ &T::operator(); };
		template<typename T> concept ContextType = std::is_base_of_v<FQueryContext, T>;
	
		template<typename T>
		struct TFunctionInfoImpl
		{
			static constexpr bool bIsValidQueryFunction = false;
			using ContextType = void;
			using ReturnType = void;
			static constexpr int32 CapabilityCount = 0;
			inline static const TConstArrayView<FName> Capabilities;
		};

		template<typename Return, ContextType Context, typename... Args>
		struct TFunctionInfoImpl<Return (*)(Context&, Args...)>
		{
			static constexpr bool bIsValidQueryFunction = true;
			using ContextType = Context;
			using ReturnType = Return;
			static constexpr int32 CapabilityCount = IContextContract::CountSupportedCapabilities<typename Context::Capabilities>();
			inline static const TConstArrayView<FName> Capabilities = IContextContract::SupportedCapabilitiesList<typename Context::Capabilities>();
		};

		template<typename Class, typename Return, ContextType Context, typename... Args>
		struct TFunctionInfoImpl<Return(Class::*)(Context&, Args...)>
		{
			static constexpr bool bIsValidQueryFunction = true;
			using ContextType = Context;
			using ReturnType = Return;
			static constexpr int32 CapabilityCount = IContextContract::CountSupportedCapabilities<typename Context::Capabilities>();
			inline static const TConstArrayView<FName> Capabilities = IContextContract::SupportedCapabilitiesList<typename Context::Capabilities>();
		};

		template<typename Class, typename Return, ContextType Context, typename... Args>
		struct TFunctionInfoImpl<Return(Class::*)(Context&, Args...) const>
		{
			static constexpr bool bIsValidQueryFunction = true;
			using ContextType = Context;
			using ReturnType = Return;
			static constexpr int32 CapabilityCount = IContextContract::CountSupportedCapabilities<typename Context::Capabilities>();
			inline static const TConstArrayView<FName> Capabilities = IContextContract::SupportedCapabilitiesList<typename Context::Capabilities>();
		};

		template<bool IsFunctor, typename FunctionType>
		struct TFunctionInfoSelection {};

		template<typename FunctionType>
		struct TFunctionInfoSelection<true, FunctionType>
		{
			using Type = TFunctionInfoImpl<decltype(&FunctionType::operator())>;
		};

		template<typename FunctionType>
		struct TFunctionInfoSelection<false, FunctionType>
		{
			using Type = TFunctionInfoImpl<FunctionType>;
		};
		
		template<typename FunctionType>
		using TFunctionInfo = TFunctionInfoSelection<FunctorType<FunctionType>, FunctionType>::Type;
	}

	template<typename ReturnType, typename FunctionType>
	TQueryFunction<ReturnType> BuildQueryFunction(FunctionType&& Function)
	{
		using FunctionInfo = Private::TFunctionInfo<FunctionType>;

		static_assert(FunctionInfo::bIsValidQueryFunction, "The provided function is not compatible with a query callback. "
			"Likely errors are missing a query context or having incompatible arguments.");
		static_assert(std::is_convertible_v<typename FunctionInfo::ReturnType, ReturnType>,
			"The result of the provided function is not compatible with the query function that's being constructed.");

		TQueryFunction<ReturnType> Result;
		Result.Capabilities = FunctionInfo::Capabilities;
		Result.Function =
			[Callback = Forward<FunctionType>(Function)](IContextContract& Contract)
			{
				typename FunctionInfo::ContextType Context(Contract);
				if constexpr (std::is_same_v<ReturnType, void>)
				{
					Callback(Context);
				}
				else
				{
					return Callback(Context);
				}
			};
		return Result;
	}
} // namespace UE::Editor::DataStorage::Queries
