// Copyright Epic Games, Inc. All Rights Reserved.

#include <functional>
#include <type_traits>
#include "DataStorage/CommonTypes.h"
#include "DataStorage/Handles.h"
#include "Elements/Framework/TypedElementQueryCapabilities.h"
#include "Elements/Framework/TypedElementQueryCapabilityForwarder.h"
#include "Elements/Framework/TypedElementQueryContract.h"
#include "Elements/Framework/TypedElementQueryFunctionArguments.h"

namespace UE::Editor::DataStorage::Queries
{
	namespace Private
	{
		template<typename T> concept FunctorType = requires{ &T::operator(); };
		
		template<typename T>
		struct TFunctionInfoImpl
		{
			using ArgumentInfo = TArgumentInfo<>;

			static constexpr bool bIsValidQueryFunction = false;
			using ReturnType = void;
		};

		template<typename Return, typename... Args>
		struct TFunctionInfoImpl<Return(*)(Args...)>
		{
			using ArgumentInfo = TArgumentInfo<Args...>;

			static constexpr bool bIsValidQueryFunction = true;
			using ReturnType = Return;			
		};

		template<typename Class, typename Return, typename... Args>
		struct TFunctionInfoImpl<Return(Class::*)(Args...)>
		{
			using ArgumentInfo = TArgumentInfo<Args...>;

			static constexpr bool bIsValidQueryFunction = true;
			using ReturnType = Return;
		};

		template<typename Class, typename Return, typename... Args>
		struct TFunctionInfoImpl<Return(Class::*)(Args...) const>
		{
			using ArgumentInfo = TArgumentInfo<Args...>;

			static constexpr bool bIsValidQueryFunction = true;
			using ReturnType = Return;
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
		struct TFunctionInfo
		{
			using Base = TFunctionInfoSelection<FunctorType<FunctionType>, FunctionType>::Type;
			
			static constexpr bool bIsValidQueryFunction = Base::bIsValidQueryFunction;
			using ReturnType = typename Base::ReturnType;

			using ArgumentInfo = typename Base::ArgumentInfo;
			using ContextType = typename ArgumentInfo::ContextType;
		};
	}

	template<typename ReturnType>
	template<EFunctionCallConfig Config>
	ReturnType TQueryFunction<ReturnType>::Call(IContextContract& Contract, IQueryFunctionResponse& Response)
	{
		const void** ConstColumnsData = static_cast<const void**>(alloca(sizeof(void*) * ConstColumnTypes.Num()));
		void** MutableColumnsData = static_cast<void**>(alloca(sizeof(void*) * MutableColumnTypes.Num()));

		Response.GetConstColumns(TArrayView<const void*>(ConstColumnsData, ConstColumnTypes.Num()), ConstColumnTypes);
		Response.GetMutableColumns(TArrayView<void*>(MutableColumnsData, MutableColumnTypes.Num()), MutableColumnTypes);

		if constexpr (EnumHasAnyFlags(Config, EFunctionCallConfig::VerifyColumns))
		{
			bool bMissingColumn = false;
			for (const void* Column : TArrayView<const void*>(ConstColumnsData, ConstColumnTypes.Num()))
			{
				bMissingColumn = bMissingColumn || Column == nullptr;
			}
			for (void* Column : TArrayView<void*>(MutableColumnsData, MutableColumnTypes.Num()))
			{
				bMissingColumn = bMissingColumn || Column == nullptr;
			}
			if (bMissingColumn)
			{
				if constexpr (std::is_same_v<void, ReturnType>)
				{
					return;
				}
				else
				{
					return ReturnType{};
				}
			}
		}

		return Function(
			Contract,
			TConstArrayView<const void*>(ConstColumnsData, ConstColumnTypes.Num()),
			TConstArrayView<void*>(MutableColumnsData, MutableColumnTypes.Num()));
	}

	template<typename ReturnType, typename FunctionType>
	TQueryFunction<ReturnType> BuildQueryFunction(FunctionType&& Function)
	{
		using FunctionInfo = Private::TFunctionInfo<FunctionType>;
		using ArgumentInfo = typename FunctionInfo::ArgumentInfo;
		using ContextType = typename FunctionInfo::ContextType;

		static_assert(FunctionInfo::bIsValidQueryFunction, "The provided function is not compatible with a query callback. "
			"Likely errors are missing a query context or having incompatible arguments.");
		static_assert(std::is_convertible_v<typename FunctionInfo::ReturnType, ReturnType>,
			"The result of the provided function is not compatible with the query function that's being constructed.");

		TQueryFunction<ReturnType> Result;
		if constexpr (!std::is_same_v<void, ContextType>)
		{
			Result.Capabilities = IContextContract::SupportedCapabilitiesList<typename ContextType::Capabilities>();
		}
		Result.ConstColumnTypes = ArgumentInfo::ListConstColumns();
		Result.MutableColumnTypes = ArgumentInfo::ListMutableColumns();
		Result.Function =
			[Callback = Forward<FunctionType>(Function)]
			(IContextContract& Contract, TConstArrayView<const void*> ConstColumns, TConstArrayView<void*> MutableColumns)
			{
				using ArgumentList = typename ArgumentInfo::ArgumentList;

				ArgumentList Arguments;
				if constexpr (!std::is_same_v<void, ContextType>)
				{
					ArgumentInfo::SetContext(Arguments, Contract);
				}
				ArgumentInfo::SetConstColumns(Arguments, ConstColumns);
				ArgumentInfo::SetMutableColumns(Arguments, MutableColumns);

				return Arguments.ApplyBefore(Callback);
			};
		return Result;
	}
} // namespace UE::Editor::DataStorage::Queries
