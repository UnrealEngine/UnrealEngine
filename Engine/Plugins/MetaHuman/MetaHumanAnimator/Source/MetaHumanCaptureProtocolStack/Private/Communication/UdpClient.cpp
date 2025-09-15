// Copyright Epic Games, Inc. All Rights Reserved.

#include "Communication/UdpClient.h"

FUdpClient::FUdpClient() 
    : bRunning(false)
{
}

FUdpClient::~FUdpClient()
{
    Stop();
}

TProtocolResult<void> FUdpClient::Init(FUdpClientConfigure InConfig, FOnSocketDataReceived InReceiveHandler)
{
    if (bRunning)
    {
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
        return FCaptureProtocolError(TEXT("Can't initialize the client while running."));
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
    }

    FIPv4Endpoint Endpoint(FIPv4Address::Any, InConfig.ListenPort);

    // Prepare socket
    UdpSocket.Reset(FUdpSocketBuilder(TEXT("CPS UDP Socket"))
                    .AsNonBlocking()
                    .AsReusable()
                    .BoundToEndpoint(Endpoint)
                    .WithReceiveBufferSize(BufferSize)
                    .WithSendBufferSize(BufferSize)
                    .Build());

    if (!UdpSocket)
    {
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
        return FCaptureProtocolError(TEXT("Failed to create a client socket"));
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
    }

	if (!InConfig.MulticastIpAddress.IsEmpty())
	{
		FIPv4Endpoint MulticastEndpoint;
		FString MulticastHostAnDPort = FString::Format(TEXT("{0}:{1}"), { InConfig.MulticastIpAddress, InConfig.ListenPort });

		CHECK_BOOL(FIPv4Endpoint::FromHostAndPort(MulticastHostAnDPort, MulticastEndpoint));
        CHECK_BOOL(UdpSocket->JoinMulticastGroup(*MulticastEndpoint.ToInternetAddr()));
        CHECK_BOOL(UdpSocket->SetMulticastLoopback(true));
    }

    // Prepare receiver
    UdpReceiver.Reset(new FUdpSocketReceiver(UdpSocket.Get(), FTimespan::FromMilliseconds(ThreadWaitTime), TEXT("CPS RECEIVER-FUdpCommunication")));

    UdpReceiver->OnDataReceived() = MoveTemp(InReceiveHandler);

    return ResultOk;
}

TProtocolResult<void> FUdpClient::Start()
{
    if (bRunning)
    {
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
        return FCaptureProtocolError(TEXT("The client is already started"));
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
    }

    UdpReceiver->Start();

    bRunning = true;
        
    return ResultOk;
}

TProtocolResult<void> FUdpClient::Stop()
{
    if (!bRunning)
    {
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
        return FCaptureProtocolError(TEXT("The client is already stopped"));
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
    }

    UdpReceiver->Stop();
    UdpReceiver = nullptr;

    UdpSocket->Close();
    UdpSocket = nullptr;

    bRunning = false;

    return ResultOk;
}

TProtocolResult<int32> FUdpClient::SendMessage(const TArray<uint8>& InPayload, const FString& InEndpoint)
{
    if (!UdpSocket)
    {
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
        return FCaptureProtocolError(TEXT("Udp socket not configured"));
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
    }

    FIPv4Endpoint Endpoint;
    FIPv4Endpoint::FromHostAndPort(InEndpoint, Endpoint);

    TSharedRef<FInternetAddr> Address = Endpoint.ToInternetAddr();

    int32 Sent = 0;
    bool Result = UdpSocket->SendTo(InPayload.GetData(), InPayload.Num(), Sent, *Address);
    if (!Result)
    {
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
        return FCaptureProtocolError(TEXT("Failed to send the data"));
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
    }

    return Sent;
}
