// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "IO/IoHash.h"

struct FQueryInfo
{
	const ANSICHAR* Name = nullptr;

	// Bump when the query's code changes what it produces
	uint32 Version = 0;

	// Hash of the name and version. The start of the identity of every execution of this query.
	FIoHash BaseIdentity;
};

// Names a query function. Declare one static instance beside each query.
class FQueryRegistration
{
public:
	template <typename TFunction>
	FQueryRegistration(TFunction* Function, const ANSICHAR* Name, uint32 Version)
	{
		Register(reinterpret_cast<UPTRINT>(Function), Name, Version);
	}

private:
	static void Register(UPTRINT Function, const ANSICHAR* Name, uint32 Version);
};

// Asserts if the function was never registered.
const FQueryInfo& FindQueryInfoByAddress(UPTRINT Function);

template <typename TFunction>
const FQueryInfo& FindQueryInfo(TFunction* Function)
{
	return FindQueryInfoByAddress(reinterpret_cast<UPTRINT>(Function));
}
