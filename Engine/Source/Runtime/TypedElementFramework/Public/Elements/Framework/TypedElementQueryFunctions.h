// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <type_traits>
#include "Containers/ContainersFwd.h"
#include "Elements/Framework/TypedElementQueryCapabilities.h"
#include "Elements/Framework/TypedElementQueryFunctionArgumentTypes.h"
#include "Elements/Framework/TypedElementRowHandleArrayView.h"
#include "Misc/EnumClassFlags.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

class UScriptStruct;

namespace UE::Editor::DataStorage::Queries
{
	struct IContextContract;

	struct IQueryFunctionResponse
	{
		virtual ~IQueryFunctionResponse() = default;
		
		virtual FRowHandleArrayView GetBatchRows() const = 0;
		virtual void GetConstColumns(TArrayView<const void*> ColumnsData, TConstArrayView<const UScriptStruct*> ColumnTypes) const = 0;
		virtual void GetMutableColumns(TArrayView<void*> ColumnsData, TConstArrayView<const UScriptStruct*> ColumnTypes) = 0;
		// Only called when a batch is broken up in individual rows for the current active call.
		virtual void SetCurrentRow(RowHandle Row) = 0;
	};

	enum class EFunctionCallConfig
	{
		None = 0,
		/** If not all columns could be retrieved, return the default value for the return type, if applicable, and don't call the function. */
		VerifyColumns = 1 << 0,
	};
	ENUM_CLASS_FLAGS(EFunctionCallConfig);

	/** Storage for a function that can be used as part of a query.  */
	template<typename ReturnType>
	class TQueryFunctionBase
	{
	public:
		using ContractType = IContextContract&;
		using FunctionResponseType = IQueryFunctionResponse&;
		using FunctionSpecializationCallback = bool(*)(FunctionResponseType Response, TArrayView<const void*> ConstColumns, TArrayView<void*> MutableColumns);
	
		using WrapperFunctionType = TFunction<EFlowControl(TResult<ReturnType>& Result, ContractType Contract,
				FunctionResponseType Response, FunctionSpecializationCallback Specialization)>;

		TConstArrayView<const UScriptStruct*> ConstColumnTypes;
		TConstArrayView<const UScriptStruct*> MutableColumnTypes;
		WrapperFunctionType Function;
		bool bIsSingleRowProcessor;

	protected:
		template<EFunctionCallConfig Config>
		EFlowControl CallInternal(TResult<ReturnType>& Result, ContractType Contract, FunctionResponseType Response) const;
	};

	template<typename ReturnType>
	class TQueryFunction final : public TQueryFunctionBase<ReturnType>
	{
	public:
		using typename TQueryFunctionBase<ReturnType>::FunctionResponseType;

		template<EFunctionCallConfig Config>
		EFlowControl Call(TResult<ReturnType>& Result, IContextContract& Contract, FunctionResponseType Response) const
		{
			return this->template CallInternal<Config>(Result, Contract, Response);
		}

		EFlowControl Call(TResult<ReturnType>& Result, IContextContract& Contract, FunctionResponseType Response) const
		{
			return this->template CallInternal<EFunctionCallConfig::None>(Result, Contract, Response);
		}
	};

	template<>
	class TQueryFunction<void> final : public TQueryFunctionBase<void>
	{
	public:
		using typename TQueryFunctionBase<void>::FunctionResponseType;

		template<EFunctionCallConfig Config>
		EFlowControl Call(IContextContract& Contract, FunctionResponseType Response) const
		{
			TResult<void> Dummy;
			return this->template CallInternal<Config>(Dummy, Contract, Response);
		}

		EFlowControl Call(IContextContract& Contract, FunctionResponseType Response) const
		{
			return this->Call<EFunctionCallConfig::None>(Contract, Response);
		}
	};

	template<typename Return, FunctionType Function>
	TQueryFunction<Return> BuildQueryFunction(Function&& Callback);

} // namespace UE::Editor::DataStorage::Queries

#include "Elements/Framework/TypedElementQueryFunctions.inl"
