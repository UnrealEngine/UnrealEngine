// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Discovery/Communication/DiscoveryCommunication.h"
#include "Discovery/Communication/DiscoveryPacket.h"

#include "Discovery/Messages/DiscoveryRequest.h"
#include "Discovery/Messages/DiscoveryResponse.h"
#include "Discovery/Messages/DiscoveryNotify.h"

#include "Utility/Error.h"

#define UE_API METAHUMANCAPTUREPROTOCOLSTACK_API

class FDiscoveryMessenger final
{
public:

    DECLARE_DELEGATE_OneParam(FOnResponseArrived, FDiscoveryResponse InResponse);
    DECLARE_DELEGATE_OneParam(FOnNotifyArrived, FDiscoveryNotify InResponse);

    UE_API FDiscoveryMessenger();
    UE_API ~FDiscoveryMessenger();

    UE_API TProtocolResult<void> Start();
    UE_API TProtocolResult<void> Stop();

    UE_API TProtocolResult<void> SendMulticastRequest();

    UE_API void SetResponseHandler(FOnResponseArrived InOnResponse);
    UE_API void SetNotifyHandler(FOnNotifyArrived InOnNotify);

private:

    UE_API void OnPacketArrived(FDiscoveryPacket InPacket);

    FDiscoveryCommunication Communication;

    FOnResponseArrived OnResponse;
    FOnNotifyArrived OnNotify;
};

#undef UE_API
