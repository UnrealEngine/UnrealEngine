// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "Elements/Framework/TypedElementQueryCapabilities.h"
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
		
		virtual void GetConstColumns(TArrayView<const void*> ColumnsData, TConstArrayView<const UScriptStruct*> ColumnTypes) = 0;
		virtual void GetMutableColumns(TArrayView<void*> ColumnsData, TConstArrayView<const UScriptStruct*> ColumnTypes) = 0;
	};

	enum class EFunctionCallConfig
	{
		None = 0,
		/** If not all columns could be retrieved, return the default value for the return type instead of calling the function. */
		VerifyColumns = 1 << 0,
	};
	ENUM_CLASS_FLAGS(EFunctionCallConfig);

	/** Storage for a function that can be used as part of a query.  */
	template<typename ReturnType>
	struct TQueryFunction
	{
		TConstArrayView<FName> Capabilities;
		TConstArrayView<const UScriptStruct*> ConstColumnTypes;
		TConstArrayView<const UScriptStruct*> MutableColumnTypes;
		TFunction<ReturnType(IContextContract& Contract, TConstArrayView<const void*> ConstColumns, TConstArrayView<void*> MutableColumns)> Function;

		template<EFunctionCallConfig Config = EFunctionCallConfig::None>
		ReturnType Call(IContextContract& Contract, IQueryFunctionResponse& Response);
	};

	template<typename ReturnType, typename FunctionType>
	TQueryFunction<ReturnType> BuildQueryFunction(FunctionType&& Function);
} // namespace UE::Editor::DataStorage::Queries

#include "Elements/Framework/TypedElementQueryFunctions.inl"
