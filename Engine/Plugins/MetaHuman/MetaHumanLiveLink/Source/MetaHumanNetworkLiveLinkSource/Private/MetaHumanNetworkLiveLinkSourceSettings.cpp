// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanNetworkLiveLinkSourceSettings.h"

#include "MetaHumanNetworkLiveLinkSource.h"

#include "Internationalization/Regex.h"

const FRegexPattern UMetaHumanNetworkLiveLinkSourceSettings::IPAddressRegexPattern = FRegexPattern(TEXT("^((25[0-5]|(2[0-4]|1\\d|[1-9]|)\\d)\\.?\\b){4}$"));

void UMetaHumanNetworkLiveLinkSourceSettings::Init(FMetaHumanNetworkLiveLinkSource* InSource, const FString& InConnectionString)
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
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Error, TEXT("Failed to extract address and port from connection string: '%s'"), *InConnectionString)
		return;
	}

	const bool bIsIntegerPortString = PortString.IsNumeric() && !PortString.Contains(".");
	if (!bIsIntegerPortString)
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Error, TEXT("Port string '%s' contains non-integer characters."), *PortString)
		return;
	}

	Address = ParsedAddress;
	Port = FCString::Atoi(*PortString);
}

void UMetaHumanNetworkLiveLinkSourceSettings::SetAddress(const FString& InAddress)
{
	Address = InAddress;
}

void UMetaHumanNetworkLiveLinkSourceSettings::SetPort(const uint16 InPort)
{
	Port = InPort;
}

void UMetaHumanNetworkLiveLinkSourceSettings::SetSubjectName(const FString& InSubjectName)
{
	SubjectName = InSubjectName;
}

bool UMetaHumanNetworkLiveLinkSourceSettings::RequestConnect()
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

bool UMetaHumanNetworkLiveLinkSourceSettings::IsAddressValid() const
{
	FRegexMatcher RegexMatcher(IPAddressRegexPattern, Address);
	return RegexMatcher.FindNext();
}

const FString& UMetaHumanNetworkLiveLinkSourceSettings::GetAddress() const
{
	return Address;
}

const uint16 UMetaHumanNetworkLiveLinkSourceSettings::GetPort() const
{
	return Port;
}

const FString& UMetaHumanNetworkLiveLinkSourceSettings::GetSubjectName() const
{
	return SubjectName;
}

void UMetaHumanNetworkLiveLinkSourceSettings::UpdateConnectionString()
{
	ConnectionString = FString::Format(TEXT("{0}:{1}"),{ Address, Port }); 
}
