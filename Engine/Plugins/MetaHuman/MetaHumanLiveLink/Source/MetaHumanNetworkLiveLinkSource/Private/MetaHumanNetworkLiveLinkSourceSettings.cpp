// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanNetworkLiveLinkSourceSettings.h"

#include "MetaHumanNetworkLiveLinkSource.h"

#include "IPAddress.h"

void UMetaHumanNetworkLiveLinkSourceSettings::Init(FMetaHumanNetworkLiveLinkSource* InSource, const FString& InConnectionString)
{
	Source = InSource;
	
	if (InConnectionString.IsEmpty())
	{
		return;
	}
	
	FString ParsedHost, PortString;
	const bool bSplitSuccess = InConnectionString.Split(TEXT(":"), &ParsedHost, &PortString);

	if (!bSplitSuccess)
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Error, TEXT("Failed to extract host and port from connection string: '%s'"), *InConnectionString)
		return;
	}

	const bool bIsIntegerPortString = PortString.IsNumeric() && !PortString.Contains(".");
	if (!bIsIntegerPortString)
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Error, TEXT("Port string '%s' contains non-integer characters."), *PortString)
		return;
	}

	Host = ParsedHost;
	Port = FCString::Atoi(*PortString);
}

void UMetaHumanNetworkLiveLinkSourceSettings::SetHost(const FString& InHost)
{
	Host = InHost;
}

void UMetaHumanNetworkLiveLinkSourceSettings::SetPort(const uint16 InPort)
{
	Port = InPort;
}

bool UMetaHumanNetworkLiveLinkSourceSettings::RequestConnect()
{
	check(Source);

	if (!IsValid())
	{
		return false;
	}

	Source->Connect(this);

	UpdateConnectionString();

	return true;
}

bool UMetaHumanNetworkLiveLinkSourceSettings::IsValid() const
{
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get();
	check(SocketSubsystem);

	TSharedRef<FInternetAddr> TestAddress = SocketSubsystem->CreateInternetAddr();
	bool bIsValidAddress = false;
	TestAddress->SetIp(*Host, bIsValidAddress);
	return bIsValidAddress;
}

const FString& UMetaHumanNetworkLiveLinkSourceSettings::GetHost() const
{
	return Host;
}

const uint16 UMetaHumanNetworkLiveLinkSourceSettings::GetPort() const
{
	return Port;
}

void UMetaHumanNetworkLiveLinkSourceSettings::UpdateConnectionString()
{
	ConnectionString = FString::Format(TEXT("{0}:{1}"),{ Host, Port }); 
}
