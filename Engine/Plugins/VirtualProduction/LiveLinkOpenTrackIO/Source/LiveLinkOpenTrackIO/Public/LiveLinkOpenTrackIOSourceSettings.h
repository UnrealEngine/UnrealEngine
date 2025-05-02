// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkSourceSettings.h"

#include "LiveLinkOpenTrackIOConnectionSettings.h"

#include "LiveLinkOpenTrackIOSourceSettings.generated.h"

UCLASS()
class LIVELINKOPENTRACKIO_API ULiveLinkOpenTrackIOSourceSettings : public ULiveLinkSourceSettings
{
	GENERATED_BODY()

public:

	/** Protocol being used for the connection. */
	UPROPERTY()
	ELiveLinkOpenTrackIONetworkProtocol Protocol = ELiveLinkOpenTrackIONetworkProtocol::Multicast;

	/**
	 * The Multicast port to receive packets on.
	 *
	 * The default value 55555 per OpenTrackIO specifications.
	 */
	UPROPERTY(EditAnywhere, Category = Transport, meta = (
		EditCondition = "Protocol == ELiveLinkOpenTrackIONetworkProtocol::Multicast",
		EditConditionHides
	))
	uint16 MulticastPort = 55555;

	/**
	 * The IP endpoint to listen to and send packets from.  
	 *
	 * The format is IP_ADDRESS:PORT_NUMBER.
	 * 0.0.0.0:0 will bind to the default network adapter on Windows,
	 * and all available network adapters on other operating systems.
	 *
	 */
	UPROPERTY(EditAnywhere, Category=Transport)
	FString UnicastEndpoint = TEXT("0.0.0.0:0");

	/**
	 * The assigned IP address and port used by the socket layer.  This is for inspection of the connection
	 * setup by the source via either blueprint or details panels for the source. 
	 *
	 * If this value starts with 0.0.0.0 then any adapter can be used with the given port number.
	 * The format is IP_ADDRESS:PORT_NUMBER.
	 *
	 * If no receiver is setup then this value will be an empty string. 
	 *
	 */
	UPROPERTY(VisibleAnywhere, Category=Transport, meta = (
		EditCondition = "Protocol == ELiveLinkOpenTrackIONetworkProtocol::Unicast",
		EditConditionHides
		))
	FString AssignedUnicastEndpoint = TEXT("");


	/**
	 * Emit subjects for each transform included in the OpenTrackIO channel.
	 */
	UPROPERTY(EditAnywhere, Category=Subjects)
	bool bEnableSubjectsPerTransform = false;
};
