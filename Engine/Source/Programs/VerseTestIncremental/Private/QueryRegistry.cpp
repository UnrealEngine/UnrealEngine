// Copyright Epic Games, Inc. All Rights Reserved.

#include "QueryRegistry.h"

#include "Containers/Map.h"
#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CString.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseQueryRegistry, Display, All);

// Keyed by function address. A function so that it exists before the first static registration runs.
static TMap<UPTRINT, FQueryInfo>& GetQueryInfos()
{
	static TMap<UPTRINT, FQueryInfo> Infos;
	return Infos;
}

void FQueryRegistration::Register(UPTRINT Function, const ANSICHAR* Name, uint32 Version)
{
	TMap<UPTRINT, FQueryInfo>& Infos = GetQueryInfos();
	checkf(!Infos.Contains(Function), TEXT("Query `%hs` was registered twice."), Name);
	for (const TPair<UPTRINT, FQueryInfo>& Existing : Infos)
	{
		checkf(FCStringAnsi::Strcmp(Existing.Value.Name, Name) != 0, TEXT("Two queries are registered as `%hs`."), Name);
	}

	FIoHashBuilder Builder;
	Builder.Update(Name, static_cast<uint64>(FCStringAnsi::Strlen(Name)));
	Builder.Update(&Version, sizeof(Version));

	Infos.Add(Function, FQueryInfo{Name, Version, Builder.Finalize()});
}

const FQueryInfo& FindQueryInfoByAddress(UPTRINT Function)
{
	const FQueryInfo* Info = GetQueryInfos().Find(Function);
	if (Info == nullptr)
	{
		// Logged first: a failed check prints nothing in this host.
		UE_LOGF(LogVerseQueryRegistry, Error, "A query function was executed without an FQueryRegistration.");
	}
	check(Info != nullptr);
	return *Info;
}
