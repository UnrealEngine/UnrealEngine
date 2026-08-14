// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkFaceSourceSettings.h"

#include "LiveLinkFaceSource.h"

#include "Internationalization/Regex.h"

#include "Network/NetworkMisc.h"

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

	Source->Connect(this);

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
