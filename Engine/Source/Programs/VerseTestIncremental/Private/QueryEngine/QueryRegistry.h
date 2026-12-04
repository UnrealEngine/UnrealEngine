// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "QueryEngine/QueryArguments.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "IO/IoHash.h"
#include "Memory/MemoryView.h"
#include "Misc/AssertionMacros.h"
#include "Templates/Tuple.h"

#include <type_traits>
#include <utility>

class IQueryContext;
class IQuerySession;

// Calls the query function at the address. Arguments is the Ness blob of its TQueryArguments.
using FQueryInvoker = void(UPTRINT Function, IQueryContext& Context, const FIoHash& QueryIdentity, FMemoryView Arguments);

enum class EQueryValidation : uint8
{
	Dependencies, // Out of date when a handle it opened changes content
	External,     // Opens nothing the session tracks. Out of date when the host says so, see IQuerySession::BeginSession.
};

// What a session knows of one query function. IQuerySession::RegisterQuery makes it and returns it, for the setters
// to be chained.
class FQueryRegistration
{
public:
	template <typename TOutput, typename... TInputs>
	FQueryRegistration(void (*InFunction)(IQueryContext&, TOutput, TInputs...), const ANSICHAR* InName)
		: Name(InName)
		, BaseIdentity(MakeBaseIdentity(InName, DescribeSignature<TOutput, TInputs...>()))
		, Function(reinterpret_cast<UPTRINT>(InFunction))
		, Invoke(&InvokeFunction<TOutput, TInputs...>)
		, GetArgumentsSchemaHash(&HashArgumentsSchema<TInputs...>)
	{
	}

	FQueryRegistration(const FQueryRegistration&) = delete;
	FQueryRegistration& operator=(const FQueryRegistration&) = delete;

	// Required. Bump when the query's code changes.
	FQueryRegistration& SetVersion(uint32 InVersion);

	// See EQueryValidation::External
	FQueryRegistration& SetExternal();

	// Gives the query a struct that it reads with IQueryContext::GetQueryData: what it uses that is compiled into the
	// program, such as a table. One per type. The struct's saved bytes are kept, not the struct.
	template <Ness::CttiReflected TData>
	FQueryRegistration& AddData(const TData& InData)
	{
		AddDataBytes(&TDataItemType<TData>, SaveNessBlob(InData));
		return *this;
	}

	// Makes ReuseResult. The setters cannot be called after it.
	void Close();

	uint32 GetVersion() const { return Version; }
	EQueryValidation GetValidation() const { return Validation; }

	// Hash of the version, of the schema of the arguments, and of the type name, schema and saved bytes of each struct
	// of data. Not part of the identity.
	// A result is reused only while this is what it was when the query ran.
	const FIoHash& GetReuseResult() const;

	// The saved bytes of the struct of the type. Asserts if none was added.
	FMemoryView GetDataBytes(const FDataItemType* Type) const;

	const ANSICHAR* const Name;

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

	// See HashNessSchema. Zero for a query with no inputs.
	template <typename... TInputs>
	static FIoHash HashArgumentsSchema()
	{
		if constexpr (sizeof...(TInputs) > 0)
		{
			return HashNessSchema<TQueryArguments<std::decay_t<TInputs>...>>();
		}
		else
		{
			return FIoHash();
		}
	}

	static FIoHash MakeBaseIdentity(const ANSICHAR* Name, const FString& Signature);

	// Of the query's TQueryArguments: the structs and enums its inputs are saved as
	FIoHash (*const GetArgumentsSchemaHash)();

	void AddDataBytes(const FDataItemType* Type, TArray64<uint8>&& Bytes);

	struct FData
	{
		const FDataItemType* Type = nullptr;

		// The Ness blob of the struct
		TArray64<uint8> Bytes;
	};

	// Zero until it is set
	uint32 Version = 0;

	EQueryValidation Validation = EQueryValidation::Dependencies;

	// One per type
	TArray<FData> Data;

	FIoHash ReuseResult;
	bool bClosed = false;
};

// Names a function that registers queries with IQuerySession::RegisterQuery. Every session calls it when it is created.
// Declare one static instance in each file of queries.
class FQueryRegistrar
{
public:
	using FRegisterQueries = void(IQuerySession& Session);

	explicit FQueryRegistrar(FRegisterQueries* InRegisterQueries);

	FQueryRegistrar(const FQueryRegistrar&) = delete;
	FQueryRegistrar& operator=(const FQueryRegistrar&) = delete;

	// The first of every registrar of the process, null if there is none
	static const FQueryRegistrar* GetFirst();

	FRegisterQueries* const RegisterQueries;

	// Null for the last
	const FQueryRegistrar* const Next;
};
