// Copyright Epic Games, Inc. All Rights Reserved.

#include "QueryEngine/QueryRegistry.h"

#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"
#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CString.h"
#include "Templates/UnrealTemplate.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseQueryRegistry, Display, All);

// Registrars link themselves here during static init, so this must not need dynamic initialization.
static constinit const FQueryRegistrar* GFirstQueryRegistrar = nullptr;

FQueryRegistrar::FQueryRegistrar(FRegisterQueries* InRegisterQueries)
	: RegisterQueries(InRegisterQueries)
	, Next(GFirstQueryRegistrar)
{
	GFirstQueryRegistrar = this;
}

const FQueryRegistrar* FQueryRegistrar::GetFirst()
{
	return GFirstQueryRegistrar;
}

FQueryRegistration& FQueryRegistration::AddVersion(uint32 InVersion)
{
	check(!IsFinalized() && InVersion != 0);

	// Chained on the hash so far: the same numbers in another order give another hash
	FIoHashBuilder Builder;
	Builder.Update(VersionHash.GetBytes(), sizeof(FIoHash::ByteArray));
	Builder.Update(&InVersion, sizeof(InVersion));
	VersionHash = Builder.Finalize();
	return *this;
}

FQueryRegistration& FQueryRegistration::SetExternal()
{
	check(!IsFinalized());
	Validation = EQueryValidation::External;
	return *this;
}

void FQueryRegistration::AddDataBytes(const FDataItemType* Type, TArray64<uint8>&& Bytes)
{
	check(!IsFinalized());
	for (const FData& Entry : Data)
	{
		checkf(Entry.Type != Type, TEXT("Query `%hs` was given two structs of one type."), Name);
	}
	Data.Add(FData{Type, MoveTemp(Bytes)});
}

void FQueryRegistration::Initialize()
{
	VersionHash = FIoHash();
	Validation = EQueryValidation::Dependencies;
	Data.Reset();
	ReuseResult = FIoHash();
}

void FQueryRegistration::Finalize()
{
	check(!IsFinalized());
	if (VersionHash.IsZero())
	{
		// Logged first: a failed check prints nothing in this host.
		UE_LOGF(LogVerseQueryRegistry, Error, "Query %hs was registered without a version.", Name);
	}
	check(!VersionHash.IsZero());

	FIoHashBuilder Builder;
	Builder.Update(VersionHash.GetBytes(), sizeof(FIoHash::ByteArray));
	Builder.Update(&Validation, sizeof(Validation));

	// A saved argument or struct of data means what its schema says, enumerators included
	const FIoHash ArgumentsSchema = GetArgumentsSchemaHash();
	Builder.Update(ArgumentsSchema.GetBytes(), sizeof(FIoHash::ByteArray));
	for (const FData& Entry : Data)
	{
		const FTCHARToUTF8 TypeName(*Entry.Type->GetTypeName());
		Builder.Update(TypeName.Get(), static_cast<uint64>(TypeName.Length()));
		const FIoHash DataSchema = Entry.Type->GetSchemaHash();
		Builder.Update(DataSchema.GetBytes(), sizeof(FIoHash::ByteArray));
		Builder.Update(Entry.Bytes.GetData(), static_cast<uint64>(Entry.Bytes.Num()));
	}
	ReuseResult = Builder.Finalize();
}

const FIoHash& FQueryRegistration::GetReuseResult() const
{
	check(IsFinalized());
	return ReuseResult;
}

FMemoryView FQueryRegistration::GetDataBytes(const FDataItemType* Type) const
{
	for (const FData& Entry : Data)
	{
		if (Entry.Type == Type)
		{
			return MakeMemoryView(Entry.Bytes);
		}
	}

	// Logged first: a failed check prints nothing in this host.
	UE_LOGF(LogVerseQueryRegistry, Error, "Query %hs asked for data of type %ls, which its registration does not have.", Name, *Type->GetTypeName());
	check(false);
	return FMemoryView();
}

FIoHash FQueryRegistration::MakeBaseIdentity(const ANSICHAR* Name, const FString& Signature)
{
	const FTCHARToUTF8 SignatureUtf8(*Signature);

	FIoHashBuilder Builder;
	Builder.Update(Name, static_cast<uint64>(FCStringAnsi::Strlen(Name)));
	Builder.Update(SignatureUtf8.Get(), static_cast<uint64>(SignatureUtf8.Length()));
	return Builder.Finalize();
}
