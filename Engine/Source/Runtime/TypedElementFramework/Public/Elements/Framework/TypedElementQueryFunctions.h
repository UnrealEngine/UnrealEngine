// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "Elements/Framework/TypedElementQueryCapabilities.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

namespace UE::Editor::DataStorage::Queries
{
	struct IContextContract;

	/** Storage for a function that used as part of a query.  */
	template<typename ReturnType>
	struct TQueryFunction
	{
		TConstArrayView<FName> Capabilities;
		TFunction<ReturnType(IContextContract& Contract)> Function;
	};

	template<typename ReturnType, typename FunctionType>
	TQueryFunction<ReturnType> BuildQueryFunction(FunctionType&& Function);
} // namespace UE::Editor::DataStorage::Queries

#include "Elements/Framework/TypedElementQueryFunctions.inl"
