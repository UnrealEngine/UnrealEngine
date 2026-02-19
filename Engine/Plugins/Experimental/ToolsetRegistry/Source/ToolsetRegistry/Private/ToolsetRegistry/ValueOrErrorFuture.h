// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Future.h"
#include "Containers/UnrealString.h"
#include "Templates/UnrealTemplate.h"
#include "Templates/ValueOrError.h"

namespace UE::ToolsetRegistry::Internal
{
	// Reduces the boilerplate required to construct a completed future with a value 
	// or error 
	template<typename ValueT>
	class TValueOrErrorFuture
	{
	public:
		using FValueOrError = TValueOrError<ValueT, FString>;
		using FFuture = TFuture<FValueOrError>;

	public:
		static FFuture MakeValue(ValueT&& Value)
		{
			return MakeFulfilledPromise<FValueOrError>(::MakeValue(MoveTemp(Value))).GetFuture();
		}

		static FFuture MakeError(FString&& Error)
		{
			return MakeFulfilledPromise<FValueOrError>(::MakeError(MoveTemp(Error))).GetFuture();
		}
	};

	using FStringValueOrErrorFuture = TValueOrErrorFuture<FString>;
}