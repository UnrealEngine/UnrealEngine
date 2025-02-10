// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkSourceSettings.h"

#include "MetaHumanNetworkLiveLinkSourceSettings.generated.h"

class FMetaHumanNetworkLiveLinkSource;

UCLASS()
class METAHUMANNETWORKLIVELINKSOURCE_API UMetaHumanNetworkLiveLinkSourceSettings : public ULiveLinkSourceSettings
{
public:

	GENERATED_BODY()

	/** Initialize the source settings with the owning source and a connection string in the format 'HOST:PORT' **/
	void Init(FMetaHumanNetworkLiveLinkSource* InSource, const FString& InConnectionString);

	/** Update the stored host value **/
	void SetHost(const FString& InHost);

	/** Update the stored port value **/
	void SetPort(const uint16 InPort);

	/** Request the owning live link source to connect to the server **/
	bool RequestConnect();

	/** Check whether the stored server information is valid **/
	bool IsValid() const;

	/** Get the stored host value **/
	const FString& GetHost() const;

	/** Get the stored port value **/
	const uint16 GetPort() const;

private:

	FMetaHumanNetworkLiveLinkSource* Source = nullptr;
	FString Host;
	uint16 Port = 14785;

	void UpdateConnectionString();
	
};
