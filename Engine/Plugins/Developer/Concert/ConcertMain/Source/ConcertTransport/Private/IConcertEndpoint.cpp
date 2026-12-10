// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IConcertEndpoint.h"
#include "IConcertMessages.h"

void IConcertRemoteEndpoint::SetMessageOrderIndex(const TSharedRef<IConcertMessage>& Message, uint16 OrderIndex)
{
	Message->SetOrderIndex(OrderIndex);
}

void IConcertRemoteEndpoint::SetMessageChannelId(const TSharedRef<IConcertMessage>& Message, uint16 ChannelId)
{
	Message->SetChannelId(ChannelId);
}

void IConcertLocalEndpoint::SetMessageSendingInfo(const TSharedRef<IConcertMessage>& Message)
{
	Message->SetMessageId(FGuid::NewGuid());
	Message->SetSenderId(GetEndpointContext().EndpointId);
}

void IConcertLocalEndpoint::SetResponseSendingInfo(const TSharedRef<IConcertResponse>& Response, const FGuid& RequestMessageId)
{
	SetMessageSendingInfo(Response);
	Response->SetRequestMessageId(RequestMessageId);
}
