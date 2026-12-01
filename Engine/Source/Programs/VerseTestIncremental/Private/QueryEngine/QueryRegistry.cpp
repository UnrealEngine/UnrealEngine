// Copyright Epic Games, Inc. All Rights Reserved.

#include "QueryEngine/QueryRegistry.h"

#include "Containers/Map.h"
#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"
#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CString.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseQueryRegistry, Display, All);

// Keyed by function address. A function so that it exists before the first static registration runs.
static TMap<UPTRINT, const FQueryRegistration*>& GetQueryRegistrations()
{
	static TMap<UPTRINT, const FQueryRegistration*> Registrations;
	return Registrations;
}

void FQueryRegistration::Register() const
{
	TMap<UPTRINT, const FQueryRegistration*>& Registrations = GetQueryRegistrations();
	checkf(!Registrations.Contains(Function), TEXT("Query `%hs` was registered twice."), Name);
	for (const TPair<UPTRINT, const FQueryRegistration*>& Existing : Registrations)
	{
		checkf(FCStringAnsi::Strcmp(Existing.Value->Name, Name) != 0, TEXT("Two queries are registered as `%hs`."), Name);
	}

	Registrations.Add(Function, this);
}

FIoHash FQueryRegistration::MakeBaseIdentity(const ANSICHAR* Name, const FString& Signature)
{
	const FTCHARToUTF8 SignatureUtf8(*Signature);

	FIoHashBuilder Builder;
	Builder.Update(Name, static_cast<uint64>(FCStringAnsi::Strlen(Name)));
	Builder.Update(SignatureUtf8.Get(), static_cast<uint64>(SignatureUtf8.Length()));
	return Builder.Finalize();
}

const FQueryRegistration& FindQueryRegistrationByAddress(UPTRINT Function)
{
	const FQueryRegistration* const* Registration = GetQueryRegistrations().Find(Function);
	if (Registration == nullptr)
	{
		// Logged first: a failed check prints nothing in this host.
		UE_LOGF(LogVerseQueryRegistry, Error, "A query function was executed without an FQueryRegistration.");
	}
	check(Registration != nullptr);

	return **Registration;
}

const FQueryRegistration* FindQueryRegistrationByBaseIdentity(const FIoHash& BaseIdentity)
{
	for (const TPair<UPTRINT, const FQueryRegistration*>& Registration : GetQueryRegistrations())
	{
		if (Registration.Value->BaseIdentity == BaseIdentity)
		{
			return Registration.Value;
		}
	}
	return nullptr;
}
