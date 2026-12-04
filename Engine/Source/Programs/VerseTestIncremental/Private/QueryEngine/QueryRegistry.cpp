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

FQueryRegistration& FQueryRegistration::SetVersion(uint32 InVersion)
{
	check(!bClosed && InVersion != 0);
	Version = InVersion;
	return *this;
}

FQueryRegistration& FQueryRegistration::SetExternal()
{
	check(!bClosed);
	Validation = EQueryValidation::External;
	return *this;
}

void FQueryRegistration::AddDataBytes(const FDataItemType* Type, TArray64<uint8>&& Bytes)
{
	check(!bClosed);
	for (const FData& Entry : Data)
	{
		checkf(Entry.Type != Type, TEXT("Query `%hs` was given two structs of one type."), Name);
	}
	Data.Add(FData{Type, MoveTemp(Bytes)});
}

void FQueryRegistration::Close()
{
	check(!bClosed);
	if (Version == 0)
	{
		// Logged first: a failed check prints nothing in this host.
		UE_LOGF(LogVerseQueryRegistry, Error, "Query %hs was registered without a version.", Name);
	}
	check(Version != 0);

	FIoHashBuilder Builder;
	Builder.Update(&Version, sizeof(Version));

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
	bClosed = true;
}

const FIoHash& FQueryRegistration::GetReuseResult() const
{
	check(bClosed);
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
