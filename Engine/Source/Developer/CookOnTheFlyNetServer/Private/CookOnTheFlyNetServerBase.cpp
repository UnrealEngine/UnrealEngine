// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CookOnTheFlyNetServerBase.h"
#include "Serialization/BufferArchive.h"
#include "Interfaces/ITargetPlatform.h"
#include "Serialization/ArrayReader.h"
#include "HAL/RunnableThread.h"
#include "SocketSubsystem.h"
#include "IPAddress.h"

FCookOnTheFlyClientConnectionBase::FCookOnTheFlyClientConnectionBase(FCookOnTheFlyNetworkServerBase& InOwner)
	: Owner(InOwner)
{
}

FCookOnTheFlyClientConnectionBase::~FCookOnTheFlyClientConnectionBase()
{
	StopWorkerThread();
	NotifyClientDisconnected();
}

void FCookOnTheFlyClientConnectionBase::NotifyClientDisconnected()
{
	if (!bClientConnectedBroadcasted)
	{
		return;
	}
	bClientConnectedBroadcasted = false;

	if (Owner.ClientDisconnectedEvent.IsBound())
	{
		Owner.ClientDisconnectedEvent.Broadcast(*this);
	}
}

void FCookOnTheFlyClientConnectionBase::StopWorkerThread()
{
	// Deleting the thread stops it and waits for Run to return, so the transport this worker may still be using
	// stays valid until then. Subclasses call this before they destroy their transport, and the base destructor
	// calls it again, so the pointer is cleared.
	delete WorkerThread;
	WorkerThread = nullptr;
}

bool FCookOnTheFlyClientConnectionBase::Initialize()
{
	FArrayReader HandshakeRequestPayload;
	if (!ReceivePayload(HandshakeRequestPayload))
	{
		UE_LOGF(LogCookOnTheFlyNetworkServer, Warning, "Failed to receive handshake payload");
		return false;
	}

	TArray<FString> TargetPlatformNames;
	HandshakeRequestPayload << TargetPlatformNames;
	HandshakeRequestPayload << bIsSingleThreaded;

	bool bIsOk = true;
	FString PlatformNameString;
	if (!TargetPlatformNames.IsEmpty())
	{
		// figure out the best matching target platform for the set of valid ones
		for (int32 TPIndex = 0; TPIndex < TargetPlatformNames.Num() && !TargetPlatform; TPIndex++)
		{
			UE_LOGF(LogCookOnTheFlyNetworkServer, Verbose, "    Possible Target Platform from client: %ls", *TargetPlatformNames[TPIndex]);

			// look for a matching target platform
			for (int32 ActiveTPIndex = 0; ActiveTPIndex < Owner.ActiveTargetPlatforms.Num(); ActiveTPIndex++)
			{
				UE_LOGF(LogCookOnTheFlyNetworkServer, Verbose, "   Checking against: %ls", *Owner.ActiveTargetPlatforms[ActiveTPIndex]->PlatformName());
				if (Owner.ActiveTargetPlatforms[ActiveTPIndex]->PlatformName() == TargetPlatformNames[TPIndex])
				{
					TargetPlatform = Owner.ActiveTargetPlatforms[ActiveTPIndex];
					PlatformNameString = TargetPlatform->PlatformName();
					PlatformName = FName(PlatformNameString);
					break;
				}
			}
		}

		// if we didn't find one, reject client and also print some warnings
		if (!TargetPlatform)
		{
			// reject client we can't cook/compile shaders for you!
			UE_LOGF(LogCookOnTheFlyNetworkServer, Warning, "Unable to find target platform for client, terminating client connection!");

			for (int32 TPIndex = 0; TPIndex < TargetPlatformNames.Num(); TPIndex++)
			{
				UE_LOGF(LogCookOnTheFlyNetworkServer, Warning, "    Target platforms from client: %ls", *TargetPlatformNames[TPIndex]);
			}
			for (int32 ActiveTPIndex = 0; ActiveTPIndex < Owner.ActiveTargetPlatforms.Num(); ActiveTPIndex++)
			{
				UE_LOGF(LogCookOnTheFlyNetworkServer, Warning, "    Active target platforms on server: %ls", *Owner.ActiveTargetPlatforms[ActiveTPIndex]->PlatformName());
			}
			bIsOk = false;
		}
	}

	if (!bIsOk)
	{
		return false;
	}

	if (Owner.ClientConnectedEvent.IsBound())
	{
		Owner.ClientConnectedEvent.Broadcast(*this);
		bClientConnectedBroadcasted = true;
	}

	FBufferArchive HandshakeResponsePayload;
	HandshakeResponsePayload << bIsOk;
	HandshakeResponsePayload << PlatformNameString;
	HandshakeResponsePayload << ZenProjectId;
	HandshakeResponsePayload << ZenHostName;
	HandshakeResponsePayload << ZenHostPort;

	if (ZenHostName == "localhost")
	{
		TArray<FString> RemoteHostNames;
		ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get();
		if (SocketSubsystem != nullptr)
		{
			TArray<TSharedPtr<FInternetAddr>> Addresses;
			if (SocketSubsystem->GetLocalAdapterAddresses(Addresses))
			{
				// Lists IPv6 entries only on a host without IPv4 ones: they lose their zone here and fail on devices without IPv6 sockets
				const bool bHasIPv4 = Addresses.ContainsByPredicate([](const TSharedPtr<FInternetAddr>& Address)
				{
					return Address->GetProtocolType() == FNetworkProtocolTypes::IPv4;
				});
				for (const TSharedPtr<FInternetAddr>& Address : Addresses)
				{
					if (!bHasIPv4 || Address->GetProtocolType() == FNetworkProtocolTypes::IPv4)
					{
						RemoteHostNames.Add(Address->ToString(false));
					}
				}
			}
		}
		int32 RemoteHostNameCount = RemoteHostNames.Num();
		HandshakeResponsePayload << RemoteHostNameCount;
		for (FString RemoteHostName : RemoteHostNames)
		{
			HandshakeResponsePayload << RemoteHostName;
		}
	}

	if (!SendPayload(HandshakeResponsePayload))
	{
		return false;
	}
	bHandshakeComplete = true;

#if UE_BUILD_DEBUG
	// this thread needs more space in debug builds as it tries to log messages and such
	const static uint32 ThreadSize = 2 * 1024 * 1024;
#else
	const static uint32 ThreadSize = 1 * 1024 * 1024;
#endif
	WorkerThread = FRunnableThread::Create(this, TEXT("FCookOnTheFlyClientConnection"), ThreadSize, TPri_AboveNormal);

	return true;
}

uint32 FCookOnTheFlyClientConnectionBase::Run()
{
	while (!bStopRequested)
	{
		// read a header and payload pair
		FArrayReader Payload;
		if (!ReceivePayload(Payload))
		{
			// Stop() makes the receive fail on purpose, which is not worth a warning.
			if (!bStopRequested)
			{
				UE_LOGF(LogCookOnTheFlyNetworkServer, Warning, "ReceivePayload failed");
			}
			break;
		}
		ProcessPayload(Payload);
	}
	return 0;
}


bool FCookOnTheFlyClientConnectionBase::ProcessPayload(FArchive& Payload)
{
	using namespace UE::Cook;

	FCookOnTheFlyRequest Request;
	Payload << Request;

	return Owner.ProcessRequest(*this, Request);
}

bool FCookOnTheFlyClientConnectionBase::SendMessage(const UE::Cook::FCookOnTheFlyMessage& Message)
{
	// The connected event fires before the handshake response is sent, so a listener can reach here while the response is still
	// being written. A message sent then would be read by the client as the response.
	if (!bHandshakeComplete)
	{
		return false;
	}

	FBufferArchive Payload;
	Payload.Reserve(IntCastChecked<int32>(Message.TotalSize()));
	Payload << const_cast<UE::Cook::FCookOnTheFlyMessage&>(Message);
	return SendPayload(Payload);
}

FCookOnTheFlyNetworkServerBase::FCookOnTheFlyNetworkServerBase(const TArray<ITargetPlatform*>& InActiveTargetPlatforms)
	: ActiveTargetPlatforms(InActiveTargetPlatforms)
{

}

bool FCookOnTheFlyNetworkServerBase::ProcessRequest(FCookOnTheFlyClientConnectionBase& Connection, const UE::Cook::FCookOnTheFlyRequest& Request)
{
	using namespace UE::Cook;

	ECookOnTheFlyMessage RequestType = Request.GetMessageType();
	FHandleRequestDelegate* Handler = Handlers.Find(RequestType);
	if (!Handler)
	{
		return false;
	}
	if (!Handler->IsBound())
	{
		return false;
	}
	return Handler->Execute(Connection, Request);
}

UE::Cook::ICookOnTheFlyNetworkServer::FHandleRequestDelegate& FCookOnTheFlyNetworkServerBase::OnRequest(UE::Cook::ECookOnTheFlyMessage MessageType)
{
	FHandleRequestDelegate& Handler = Handlers.FindOrAdd(MessageType);
	return Handler;
}
