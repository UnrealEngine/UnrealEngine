// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LiveLinkFaceSourceSettings.h"

#include "LiveLinkFaceSource.h"

#include "Internationalization/Regex.h"
#include "Interfaces/IPv4/IPv4Address.h"
#include "IPAddress.h"
#include "SocketSubsystem.h"

#include "Network/NetworkMisc.h"

#define LOCTEXT_NAMESPACE "LiveLinkFaceSourceSettings"

const FString ULiveLinkFaceSourceSettings::IPAddressRegex = TEXT("^((25[0-5]|(2[0-4]|1\\d|[1-9]|)\\d)\\.?\\b){4}$");

void ULiveLinkFaceSourceSettings::Init(FLiveLinkFaceSource* InSource, const FString& InConnectionString)
{
	Source = InSource;
	
	if (InConnectionString.IsEmpty())
	{
		return;
	}
	
	FString ParsedAddress, PortString;
	const bool bSplitSuccess = InConnectionString.Split(TEXT(":"), &ParsedAddress, &PortString);

	if (!bSplitSuccess)
	{
		UE_LOGF(LogLiveLinkFaceSource, Error, "Failed to extract address and port from connection string: '%ls'", *InConnectionString)
		return;
	}

	const bool bIsIntegerPortString = PortString.IsNumeric() && !PortString.Contains(".");
	if (!bIsIntegerPortString)
	{
		UE_LOGF(LogLiveLinkFaceSource, Error, "Port string '%ls' contains non-integer characters.", *PortString)
		return;
	}

	Address = ParsedAddress;
	Port = FCString::Atoi(*PortString);
}

void ULiveLinkFaceSourceSettings::SetAddress(const FString& InAddress)
{
	Address = InAddress;
}

void ULiveLinkFaceSourceSettings::SetPort(const uint16 InPort)
{
	Port = InPort;
}

void ULiveLinkFaceSourceSettings::SetLocalAddress(TOptional<FString> InLocalAddress)
{
	LocalAddress = MoveTemp(InLocalAddress);
}

void ULiveLinkFaceSourceSettings::SetSubjectName(const FString& InSubjectName)
{
	SubjectName = InSubjectName;
}

bool ULiveLinkFaceSourceSettings::RequestConnect()
{
	check(Source);

	if (!IsAddressValid())
	{
		return false;
	}

	if (!Source->Connect(this))
	{
		return false;
	}

	UpdateConnectionString();

	return true;
}

bool ULiveLinkFaceSourceSettings::IsAddressValid() const
{
	if (Address.IsEmpty())
	{
		return false;
	}

	// Detect if it looks like an IPv4 address (starts with a digit, only digits and dots)
	const bool bLooksLikeIPv4 = UE::CaptureManager::LooksLikeIPv4(Address);

	if (bLooksLikeIPv4)
	{
		const FRegexPattern RegexPattern = FRegexPattern(IPAddressRegex);
		FRegexMatcher RegexMatcher(RegexPattern, Address);
		return RegexMatcher.FindNext();
	}

	// Validate hostname
	TOptional<FText> MaybeError = UE::CaptureManager::ValidateHostname(Address);
	return !MaybeError.IsSet();
}

const FString& ULiveLinkFaceSourceSettings::GetAddress() const
{
	return Address;
}

const TOptional<FString>& ULiveLinkFaceSourceSettings::GetLocalAddress() const
{
	return LocalAddress;
}

const uint16 ULiveLinkFaceSourceSettings::GetPort() const
{
	return Port;
}

const FString& ULiveLinkFaceSourceSettings::GetSubjectName() const
{
	return SubjectName;
}

void ULiveLinkFaceSourceSettings::UpdateConnectionString()
{
	ConnectionString = FString::Format(TEXT("{0}:{1}"),{ Address, Port }); 
}

// Static address helpers

bool ULiveLinkFaceSourceSettings::ParseLocalAddress(const TOptional<FString>& InLocalAddress, TOptional<FIPv4Address>& OutLocalAddress, FText& OutError)
{
	OutLocalAddress.Reset();
	OutError = FText::GetEmpty();
	if (!InLocalAddress.IsSet())
	{
		return true;
	}

	TOptional<FText> ValidationError = UE::CaptureManager::ValidateIPv4Address(InLocalAddress.GetValue());
	if (ValidationError.IsSet())
	{
		OutError = ValidationError.GetValue();
		return false;
	}

	FIPv4Address ParsedAddress;
	if (!FIPv4Address::Parse(InLocalAddress.GetValue(), ParsedAddress))
	{
		OutError = LOCTEXT("InvalidLocalAddress", "Failed to parse Local Address as an IPv4 address.");
		return false;
	}

	if (ParsedAddress == FIPv4Address::Any || ParsedAddress.A == 127)
	{
		OutError = LOCTEXT("DisallowedLocalAddress", "Local Address cannot be a wildcard (0.0.0.0) or loopback (127.0.0.0/8) address.");
		return false;
	}

	OutLocalAddress = ParsedAddress;
	return true;
}

bool ULiveLinkFaceSourceSettings::ValidateLocalAddress(const TOptional<FString>& InLocalAddress, TOptional<FIPv4Address>& OutLocalAddress, FText& OutError)
{
	OutLocalAddress.Reset();
	TOptional<FIPv4Address> ParsedAddress;
	if (!ParseLocalAddress(InLocalAddress, ParsedAddress, OutError))
	{
		return false;
	}
	if (!ParsedAddress.IsSet())
	{
		return true;
	}

	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	TArray<TSharedPtr<FInternetAddr>> AdapterAddresses;
	if (!SocketSubsystem || !SocketSubsystem->GetLocalAdapterAddresses(AdapterAddresses))
	{
		OutError = LOCTEXT("LocalAddressEnumerationFailed", "Unable to enumerate local adapter addresses to validate Local Address.");
		return false;
	}

	for (const TSharedPtr<FInternetAddr>& AdapterAddress : AdapterAddresses)
	{
		if (AdapterAddress.IsValid() && AdapterAddress->GetProtocolType() == FNetworkProtocolTypes::IPv4)
		{
			uint32 AddressValue = 0;
			AdapterAddress->GetIp(AddressValue);
			if (AddressValue == ParsedAddress.GetValue().Value)
			{
				OutLocalAddress = ParsedAddress;
				return true;
			}
		}
	}

	OutError = LOCTEXT("LocalAddressUnavailable", "The selected Local Address is not currently assigned to a local IPv4 adapter.");
	return false;
}

#undef LOCTEXT_NAMESPACE
