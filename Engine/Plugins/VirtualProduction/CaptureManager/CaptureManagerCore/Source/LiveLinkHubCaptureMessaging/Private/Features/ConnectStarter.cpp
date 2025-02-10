// Copyright Epic Games, Inc. All Rights Reserved.

#include "Features/ConnectStarter.h"

#include "Async/Async.h"

#include "CaptureUtilsModule.h"

namespace UE::CaptureManager::ConnectStarter
{

static TSharedRef<FCaptureTimerManager> GetTimerManager()
{
	FCaptureUtilsModule& CaptureUtilsModule =
		FModuleManager::LoadModuleChecked<FCaptureUtilsModule>("CaptureUtils");
	return CaptureUtilsModule.GetTimerManager();
}

}

const float FConnectStarter::KeepAliveInterval = 5.0f; // seconds
const float FConnectStarter::KeepAliveTimeout = 3.0f; // seconds

FConnectStarter::FConnectStarter()
	: TimerManager(UE::CaptureManager::ConnectStarter::GetTimerManager())
{
}

FConnectStarter::~FConnectStarter()
{
	TimerManager->RemoveTimer(KeepAlive);

	{
		FScopeLock Lock(&PingMutex);
		PingContexts.Empty();
	}

	{
		FScopeLock Lock(&Mutex);
		Contexts.Empty();
	}
}

void FConnectStarter::Connect(FConnectHandler InConnectHandler)
{
	if (bConnected)
	{
		return;
	}

	FConnectRequest* Request = FMessageEndpoint::MakeMessage<FConnectRequest>();

	Request->Guid = FGuid::NewGuid();

	AddContext(Request->Guid, MoveTemp(InConnectHandler));

	Endpoint->Send(Request, Address);
}

void FConnectStarter::Disconnect()
{
	bConnected = false;

	{
		FScopeLock Lock(&Mutex);
		Contexts.Empty();
	}

	TimerManager->RemoveTimer(KeepAlive);
	Handler.ExecuteIfBound();
}

void FConnectStarter::SetDisconnectHandler(FDisconnectHandler InHandler)
{
	Handler = MoveTemp(InHandler);
}

bool FConnectStarter::IsConnected() const
{
	return bConnected;
}

void FConnectStarter::Initialize(FMessageEndpointBuilder& InBuilder)
{
	InBuilder.Handling<FConnectResponse>(this, &FConnectStarter::HandleConnectResponse)
		.Handling<FPongMessage>(this, &FConnectStarter::HandlePingResponse);
}

void FConnectStarter::SendPingRequest(FPingCallback InResponseCb)
{
	if (!bConnected)
	{
		return;
	}

	FPingMessage* Request = FMessageEndpoint::MakeMessage<FPingMessage>();
	FGuid RequestGuid = Request->Guid;

	{
		FScopeLock Lock(&PingMutex);
		PingContexts.Add(MoveTemp(RequestGuid), MoveTemp(InResponseCb));
	}

	Endpoint->Send(Request, Address);
}

void FConnectStarter::HandleConnectResponse(const FConnectResponse& InResponse, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& InContext)
{
	FScopeLock Lock(&Mutex);
	if (Contexts.Contains(InResponse.RequestGuid))
	{
		FConnectHandler Callback;
		Contexts.RemoveAndCopyValue(InResponse.RequestGuid, Callback);

		Callback.ExecuteIfBound(InResponse);
	}

	if (InResponse.Status == EStatus::Ok)
	{
		KeepAlive = 
			TimerManager->AddTimer(
				FTimerDelegate::CreateSP(this, &FConnectStarter::OnKeepAliveInterval), KeepAliveInterval, false, KeepAliveInterval);

		bConnected = true;
	}
}

void FConnectStarter::HandlePingResponse(const FPongMessage& InResponse, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& InContext)
{
	FScopeLock Lock(&Mutex);
	if (PingContexts.Contains(InResponse.RequestGuid))
	{
		FPingCallback Callback;
		PingContexts.RemoveAndCopyValue(InResponse.RequestGuid, Callback);

		Callback.ExecuteIfBound(InResponse);
	}
}

void FConnectStarter::AddContext(FGuid InGuid, FConnectHandler InHandler)
{
	FScopeLock Lock(&Mutex);
	Contexts.Add(MoveTemp(InGuid), MoveTemp(InHandler));
}

void FConnectStarter::OnKeepAliveInterval()
{
	AsyncTask(ENamedThreads::Type::AnyThread, [This = AsShared()]()
	{
		FSharedEventRef PongEvent;

		FPingMessage* Request = FMessageEndpoint::MakeMessage<FPingMessage>();
		FGuid RequestGuid = Request->Guid;

		This->SendPingRequest(FPingCallback::CreateLambda([PongEvent](const FPongMessage& InResponse) mutable
		{
			PongEvent->Trigger();
		}));

		This->Endpoint->Send(Request, This->Address);

		bool Result = PongEvent->Wait(FTimespan::FromSeconds(KeepAliveTimeout));

		if (!Result)
		{
			This->bConnected = false;

			{
				FScopeLock Lock(&This->Mutex);
				This->Contexts.Remove(RequestGuid);
			}

			This->Handler.ExecuteIfBound();
		}

		This->TimerManager->RemoveTimer(This->KeepAlive);

		if (Result)
		{
			This->KeepAlive = 
				This->TimerManager->AddTimer(
					FTimerDelegate::CreateSP(This, &FConnectStarter::OnKeepAliveInterval), KeepAliveInterval, false, KeepAliveInterval);
		}
	});
}