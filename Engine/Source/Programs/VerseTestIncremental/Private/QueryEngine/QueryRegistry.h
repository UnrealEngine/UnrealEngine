// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "QueryEngine/QueryArguments.h"

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "IO/IoHash.h"
#include "Memory/MemoryView.h"
#include "Misc/AssertionMacros.h"
#include "Templates/Tuple.h"

#include <type_traits>
#include <utility>

class IQueryContext;

// Calls the query function at the address. Arguments is the Ness blob of its TQueryArguments.
using FQueryInvoker = void(UPTRINT Function, IQueryContext& Context, const FIoHash& QueryIdentity, FMemoryView Arguments);

enum class EQueryValidation : uint8
{
	Dependencies, // Out of date when a handle it opened changes content
	External,     // Opens nothing the session tracks. Out of date when the host says so, see IQuerySession::BeginSession.
};

// Names a query function. Declare one static instance beside each query.
class FQueryRegistration
{
public:
	template <typename TOutput, typename... TInputs>
	FQueryRegistration(void (*InFunction)(IQueryContext&, TOutput, TInputs...), const ANSICHAR* InName, uint32 InVersion, EQueryValidation InValidation = EQueryValidation::Dependencies)
		: Name(InName)
		, Version(InVersion)
		, Validation(InValidation)
		, BaseIdentity(MakeBaseIdentity(InName, DescribeSignature<TOutput, TInputs...>()))
		, Function(reinterpret_cast<UPTRINT>(InFunction))
		, Invoke(&InvokeFunction<TOutput, TInputs...>)
	{
		Register();
	}

	FQueryRegistration(const FQueryRegistration&) = delete;
	FQueryRegistration& operator=(const FQueryRegistration&) = delete;

	const ANSICHAR* const Name;

	// Bump when the query's code changes
	const uint32 Version;

	const EQueryValidation Validation;

	// Hash of the name and the signature. The start of the identity of every execution of this query.
	const FIoHash BaseIdentity;

	// Address of the query function
	const UPTRINT Function;

	FQueryInvoker* const Invoke;

private:
	// The Ness names of the output and input types, in order. The output counts as the handle that reads it.
	template <typename TOutput, typename... TInputs>
	static FString DescribeSignature()
	{
		using FSignature = TQueryArguments<decltype(ToReadHandle(std::declval<std::decay_t<TOutput>>())), std::decay_t<TInputs>...>;
		const Ness::FSplitStructId Id = Ness::GetStructId<FNessIds, FSignature>();
		return GetNessGlobals().Debug.Print(Id.DeclId);
	}

	template <typename TOutput, typename... TInputs>
	static void InvokeFunction(UPTRINT Function, IQueryContext& Context, const FIoHash& QueryIdentity, FMemoryView Arguments)
	{
		std::decay_t<TOutput> OutHandle;
		OutHandle.Identity = MakeHandleIdentity(QueryIdentity, 0);

		// The arguments only exist as values while the query runs
		TQueryArguments<std::decay_t<TInputs>...> LoadedArguments;
		if constexpr (sizeof...(TInputs) > 0)
		{
			const bool bLoaded = LoadNessBlob(Arguments, LoadedArguments);
			check(bLoaded);
		}

		LoadedArguments.Values.ApplyAfter(reinterpret_cast<void (*)(IQueryContext&, TOutput, TInputs...)>(Function), Context, OutHandle);
	}

	static FIoHash MakeBaseIdentity(const ANSICHAR* Name, const FString& Signature);

	void Register() const;
};

// Asserts if the function was never registered.
const FQueryRegistration& FindQueryRegistrationByAddress(UPTRINT Function);

// Null if no registered query has this base identity.
const FQueryRegistration* FindQueryRegistrationByBaseIdentity(const FIoHash& BaseIdentity);

template <typename TFunction>
const FQueryRegistration& FindQueryRegistration(TFunction* Function)
{
	return FindQueryRegistrationByAddress(reinterpret_cast<UPTRINT>(Function));
}
