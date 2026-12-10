// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IPAddress.h"
#include "IPAddressAsyncResolve.h"
#include "SocketSubsystem.h"
#include "AddressInfoTypes.h"

void FInternetAddr::DumpAddrData() const
{
	UE_LOGF(LogSockets, Log, "Dumping Addr Data : Addr = %ls Protocol = %ls Port = %i PlatformPort = %i", *ToString(true), *GetProtocolType().ToString(), GetPort(), GetPlatformPort());
}

bool FInternetAddr::IsIPv4Mapped(const TConstArrayView<uint8> RawAddress)
{
	if (RawAddress.Num() != 16 || RawAddress[10] != 0xff || RawAddress[11] != 0xff)
	{
		return false;
	}
	for (int32 Index = 0; Index < 10; ++Index)
	{
		if (RawAddress[Index] != 0)
		{
			return false;
		}
	}
	return true;
}

FString FInternetAddr::ToStringWithZone() const
{
	const uint32 ScopeId = GetScopeId();
	return ScopeId == 0 ? ToString(false) : FString::Printf(TEXT("%s%%%u"), *ToString(false), ScopeId);
}

bool FInternetAddr::IsLinkLocal() const
{
	// An implementation without bytes to view describes them through GetRawIp.
	TArray<uint8> Copied;
	TConstArrayView<uint8> Raw = ViewRawAddress();
	if (Raw.IsEmpty())
	{
		Copied = GetRawIp();
		Raw = Copied;
	}
	if (Raw.Num() == 4)
	{
		return Raw[0] == 169 && Raw[1] == 254;
	}
	if (Raw.Num() == 16)
	{
		if (IsIPv4Mapped(Raw))
		{
			return Raw[12] == 169 && Raw[13] == 254;
		}
		return Raw[0] == 0xfe && (Raw[1] & 0xc0) == 0x80;
	}
	return false;
}

/**
 * Sets the address to return to the caller
 *
 * @param InAddr the address that is being cached
 */
FResolveInfoCached::FResolveInfoCached(const FInternetAddr& InAddr)
{
	Addr = InAddr.Clone();
}

/**
 * Copies the host name for async resolution
 *
 * @param InHostName the host name to resolve
 */
FResolveInfoAsync::FResolveInfoAsync(const ANSICHAR* InHostName) :
	ErrorCode(SE_NO_ERROR),
	bShouldAbandon(false),
	AsyncTask(this)
{
	FCStringAnsi::Strncpy(HostName,InHostName,256);
}

/**
 * Resolves the specified host name
 */
void FResolveInfoAsync::DoWork()
{
	int32 AttemptCount = 0;

	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get();

	// Make up to 3 attempts to resolve it
	do 
	{
		FAddressInfoResult GAIResults = SocketSubsystem->GetAddressInfo(ANSI_TO_TCHAR(HostName), nullptr, EAddressInfoFlags::Default, NAME_None);
		ErrorCode = GAIResults.ReturnCode;
		if (ErrorCode != SE_NO_ERROR)
		{
			if (ErrorCode == SE_HOST_NOT_FOUND || ErrorCode == SE_NO_DATA || ErrorCode == SE_ETIMEDOUT)
			{
				// Force a failure
				AttemptCount = 3;
			}
		}
		else if(GAIResults.Results.Num() > 0)
		{
			
			// Pull out the address
			Addr = GAIResults.Results[0].Address;

			// Cache for reuse
			SocketSubsystem->AddHostNameToCache(HostName, Addr);

			return;
		}
		else
		{
			ErrorCode = SE_NO_DATA;
		}

		AttemptCount++;
	}
	while (ErrorCode != SE_NO_ERROR && AttemptCount < 3 && bShouldAbandon == false);
}
