// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Network/NetworkMisc.h"
#include "SocketSubsystem.h"
#include "Misc/OutputDeviceRedirector.h"

#define LOCTEXT_NAMESPACE "NetworkUtilities"

DEFINE_LOG_CATEGORY_STATIC(LogNetworkMisc, Log, All);

namespace UE::CaptureManager
{

TOptional<FString> GetLocalIpAddress()
{
	TOptional<FString> LocalHostIPAddress;

	if (ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM))
	{
		bool bCanBindAll;
		TSharedPtr<FInternetAddr> LocalHostAddr = SocketSubsystem->GetLocalHostAddr(*GLog, bCanBindAll);

		// The client and server endpoints are FIPv4Endpoint and cannot use an IPv6 host address; IPv6 waits on them taking FInternetAddr
		if (LocalHostAddr->GetProtocolType() != FNetworkProtocolTypes::IPv4)
		{
			TArray<TSharedPtr<FInternetAddr>> AdapterAddresses;
			SocketSubsystem->GetLocalAdapterAddresses(AdapterAddresses);

			const TSharedPtr<FInternetAddr>* IPv4AdapterAddress = AdapterAddresses.FindByPredicate([](const TSharedPtr<FInternetAddr>& InAddress)
			{
				return InAddress.IsValid() && InAddress->GetProtocolType() == FNetworkProtocolTypes::IPv4;
			});

			if (!IPv4AdapterAddress)
			{
				return LocalHostIPAddress;
			}

			LocalHostAddr = *IPv4AdapterAddress;
		}

		if (LocalHostAddr->IsValid())
		{
			constexpr bool bAppendPort = false;
			LocalHostIPAddress = LocalHostAddr->ToString(bAppendPort);
		}
	}

	return LocalHostIPAddress;
}

TOptional<FString> GetLocalHostName()
{
	if (ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM))
	{
		FString HostName;
		bool bSuccess = SocketSubsystem->GetHostName(HostName);

		if (bSuccess)
		{
			return HostName;
		}
	}

	return {};
}

CAPTUREUTILS_API FString GetLocalHostNameChecked()
{
	TOptional<FString> LocalHostNameOpt = GetLocalHostName();

	if (LocalHostNameOpt.IsSet())
	{
		return *LocalHostNameOpt;
	}

	check(false);
	return TEXT("Unknown host");
}

bool LooksLikeIPv4(const FString& InMaybeIPv4)
{
	if (InMaybeIPv4.IsEmpty() || !FChar::IsDigit(InMaybeIPv4[0]))
	{
		return false;
	}

	for (TCHAR Ch : InMaybeIPv4)
	{
		if (!FChar::IsDigit(Ch) && Ch != TEXT('.'))
		{
			return false;
		}
	}

	return true;
}

TOptional<FText> ValidateIPv4Address(const FString& InIpAddress)
{
	if (InIpAddress.IsEmpty())
	{
		return LOCTEXT("IpAddress_Empty", "IP address (v4) must not be empty");
	}

	constexpr uint16 IPv4AddressMaxSize = 15;
	if (InIpAddress.Len() > IPv4AddressMaxSize)
	{
		return LOCTEXT("IpAddress_InvalidSize", "IP address (v4) contains too many characters");
	}

	// Inspect the full FString before splitting, including any embedded NULs that
	// null-terminated parsing would otherwise treat as the end of the address.
	for (TCHAR Character : InIpAddress)
	{
		if ((Character < TEXT('0') || Character > TEXT('9')) && Character != TEXT('.'))
		{
			return LOCTEXT("IpAddress_InvalidCharacters", "IP address (v4) must contain only ASCII decimal digits and dots");
		}
	}

	TArray<FString> Components;
	InIpAddress.ParseIntoArray(Components, TEXT("."), false);

	if (Components.Num() != 4)
	{
		return LOCTEXT("IpAddress_InvalidFormat", "IP address (v4) must contain exactly four dot-separated octets");
	}

	const TRange<int32> IpRange = TRange<int32>::Inclusive(0, 255);

	for (const FString& Component : Components)
	{
		if (Component.Len() < 1 || Component.Len() > 3)
		{
			return LOCTEXT("IpAddress_InvalidOctetSize", "Each IP address (v4) octet must contain 1-3 ASCII decimal digits");
		}

		const int32 ComponentNum = FCString::Atoi(*Component);
		if (!IpRange.Contains(ComponentNum))
		{
			return LOCTEXT("IpAddress_Numeric_NumbersInRange", "IP address (v4) must only contain numbers in range [0-255]");
		}
	}

	return {};
}

TOptional<FText> ValidateHostname(const FString& InHostname)
{
	if (InHostname.IsEmpty())
	{
		return LOCTEXT("Hostname_Empty", "Hostname must not be empty");
	}

	// Only letters, digits, hyphens, and dots allowed
	for (TCHAR Ch : InHostname)
	{
		const bool bIsAlpha = FChar::ToUnsigned(Ch) <= 0x7F && FChar::IsAlpha(Ch);

		if (!bIsAlpha && !FChar::IsDigit(Ch) && Ch != TEXT('-') && Ch != TEXT('.'))
		{
			return LOCTEXT("Hostname_InvalidChars",
						   "Hostname contains invalid characters. Only letters, numbers, hyphens, and dots are allowed.");
		}
	}

	// Must not be entirely numeric
	bool bAllDigits = true;
	for (TCHAR Ch : InHostname)
	{
		if (!FChar::IsDigit(Ch))
		{
			bAllDigits = false;
			break;
		}
	}

	if (bAllDigits)
	{
		return LOCTEXT("Hostname_AllNumeric", "Hostname must not be entirely numeric");
	}

	// No consecutive dots
	if (InHostname.Contains(TEXT("..")))
	{
		return LOCTEXT("Hostname_ConsecutiveDots", "Hostname must not contain consecutive dots");
	}

	TArray<FString> Segments;
	InHostname.ParseIntoArray(Segments, TEXT("."), false);

	// A single trailing dot is the legal FQDN root form; drop it before validating.
	if (Segments.Num() > 1 && Segments.Last().IsEmpty())
	{
		Segments.Pop();
	}

	for (const FString& Segment : Segments)
	{
		if (Segment.IsEmpty())
		{
			return LOCTEXT("Hostname_EmptySegment", "Hostname must not contain empty segments");
		}

		if (Segment[0] == TEXT('-') || Segment[Segment.Len() - 1] == TEXT('-'))
		{
			return LOCTEXT("Hostname_HyphenSegment", "Hostname segments cannot start or end with a hyphen");
		}
	}

	return {};
}

TOptional<FString> ResolveHostname(const FString& InHostname)
{
	if (InHostname.IsEmpty())
	{
		return NullOpt;
	}

	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!SocketSubsystem)
	{
		return NullOpt;
	}

	// Check for an IP address here, not with FInternetAddr::SetIp: given a hostname, SetIp reads an unrelated
	// leftover error code, which FSocketSubsystemWindows::TranslateErrorCode can check() on.
	const TOptional<FText> IPv4ValidationError = ValidateIPv4Address(InHostname);
	if (!IPv4ValidationError.IsSet())
	{
		return InHostname; // Already an IP, nothing to resolve
	}

	// IPv6 is not supported: callers connect through FIPv4Endpoint, which turns an IPv6 address into 0.0.0.0.
	// Supporting it needs those callers changed to take an FInternetAddr.
	// A hostname cannot contain ':', so anything with one is an IPv6 address or invalid.
	int32 ColonIndex = INDEX_NONE;
	if (InHostname.FindChar(TEXT(':'), ColonIndex))
	{
		UE_LOGF(LogNetworkMisc, Warning, "IPv6 address %ls is not supported, use an IPv4 address or a hostname", *InHostname);
		return NullOpt;
	}

	TSharedRef<FInternetAddr> Addr = SocketSubsystem->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	FAddressInfoResult GAIResult = SocketSubsystem->GetAddressInfo(*InHostname, nullptr, EAddressInfoFlags::Default, FNetworkProtocolTypes::IPv4);
	if (GAIResult.Results.Num() > 0)
	{
		FString OutputIpAddress;
		for (int32 Index = 0; Index < GAIResult.Results.Num(); ++Index)
		{
			const FAddressInfoResultData& Result = GAIResult.Results[Index];
			Addr->SetRawIp(Result.Address->GetRawIp());
		
			const FString ResolvedIpAddress = Addr->ToString(false); // false = no port suffix

			UE_LOGF(LogNetworkMisc, Verbose, "Resolved IP Address: %ls", *ResolvedIpAddress);

			if (Index == 0)
			{
				OutputIpAddress = ResolvedIpAddress;
			}
		}

		return OutputIpAddress;
	}

	return NullOpt;
}

}

#undef LOCTEXT_NAMESPACE
