// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseMessageServer.h"

#include "CoreMinimal.h"
#include "HAL/RunnableThread.h"
#include "HAL/UnrealMemory.h"
#include "Misc/CString.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "Templates/UnrealTemplate.h"
#include "uLang/Common/Common.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseMessageServer, Log, All);

namespace VerseMessageServer
{
namespace
{
TCHAR const* const VerseMessageServerName = TEXT("VerseMessageServer");
TCHAR const* const IPAddress = TEXT("127.0.0.1");
constexpr int32 MaxConnections = 5;
constexpr int32 ListenThreadStackSize = 8 * 1024;
constexpr char ContentLengthText[] = "Content-Length: ";
} // namespace

/* FVerseMessageServer
 *****************************************************************************/

FVerseMessageServer::FVerseMessageServer()
	: Socket(nullptr)
	, ClientIdCounter(1)
{
	Running.Set(false);
	StopRequested.Set(false);
}

bool FVerseMessageServer::Initialize(const int32 PortNumber)
{
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get();
	if (!SocketSubsystem)
	{
		UE_LOGF(LogVerseMessageServer, Error, "Could not get socket subsystem.");
		return false;
	}

	TArray<TSharedRef<FInternetAddr>> Addresses = SocketSubsystem->GetLocalBindAddresses();
	if (Addresses.IsEmpty())
	{
		UE_LOGF(LogVerseMessageServer, Error, "Could not find any local addresses to bind to!");
		return false;
	}

	ListenAddr = Addresses[0];
	bool bIsValidIp = false;
	ListenAddr->SetIp(IPAddress, bIsValidIp);
	if (!bIsValidIp)
	{
		UE_LOGF(LogVerseMessageServer, Error, "Could not set IP Address to %ls.", IPAddress);
		return false;
	}
	ListenAddr->SetPort(PortNumber); // TODO (jcotton): Determine a correct method for selecting a port

	// Create a server TCP socket
	Socket = SocketSubsystem->CreateSocket(NAME_Stream, VerseMessageServerName, ListenAddr->GetProtocolType());

	// Create socket and start listening on the requested port
	if (!Socket)
	{
		UE_LOGF(LogVerseMessageServer, Error, "Could not create listen socket for Verse Message Server.");
		return false;
	}

	Socket->SetReuseAddr();

	// Bind to the port
	if (!Socket->Bind(*ListenAddr))
	{
		UE_LOGF(LogVerseMessageServer, Warning, "Failed to bind listen socket %ls for Verse Message Server", *ListenAddr->ToString(true));
		return false;
	}

	// Listen for connections
	else if (!Socket->Listen(MaxConnections))
	{
		UE_LOGF(LogVerseMessageServer, Warning, "Failed to listen on socket %ls for Verse Message Server", *ListenAddr->ToString(true));
		return false;
	}

	// Now create a thread to accept connections
	Thread = FRunnableThread::Create(this, VerseMessageServerName, ListenThreadStackSize, TPri_AboveNormal);

	// Grab our address from the socket and log our IP and port
	Socket->GetAddress(*ListenAddr);
	UE_LOGF(LogVerseMessageServer, Display, "Verse message server is ready for client connections on IP: %ls, Port: %i!", *ListenAddr->ToString(true), ListenAddr->GetPort());
	return true;
}

FVerseMessageServer::~FVerseMessageServer()
{
	// Kill the running thread.
	if (Thread != NULL)
	{
		Thread->Kill(true);
		Thread = NULL;
	}

	// We are done with the socket.
	if (Socket)
	{
		Socket->Close();
		ISocketSubsystem::Get()->DestroySocket(Socket);
		Socket = NULL;
	}

	// Get rid of all connections
	PurgeConnections();
}

void FVerseMessageServer::Configure(IVerseMessageReceiver* InReceiver)
{
	// For now, allow only one receiver and disallow changing the receiver while there are connections
	if (InReceiver && InReceiver != Receiver && ensure(!Receiver && !Connections.Num()))
	{
		InReceiver->Configure(this);
		Receiver = InReceiver;
	}
}

bool FVerseMessageServer::SendMessageToClient(const uLang::CUTF8String& InMessage, const EClientId ClientId)
{
	// We currently only support sending messages out to a single client. We simply choose the first client we find and send the message if we don't have one specified.
	FSocket* ClientSocket = nullptr;
	EClientId ClientSocketId = ClientId;
	if (ClientId == EClientId::Default)
	{
		TArray<EClientId> Keys;
		Connections.GetKeys(Keys);
		if (Keys.IsEmpty())
		{
			UE_LOGF(LogVerseMessageServer, Display, "No connected clients to send request to!");
			return false;
		}
		ClientSocketId = Keys.Top();
	}

	if (FSocket** ClientSocketPtr = Connections.Find(ClientSocketId))
	{
		ClientSocket = *ClientSocketPtr;
	}

	if (!ClientSocket)
	{
		UE_LOGF(LogVerseMessageServer, Display, "Error sending message! Could not find client (Id %i)!", EnumToUnderlyingType(ClientId));
		return false;
	}

	uLang::CUTF8String MessageContent("Content-Length: %d\r\n\r\n%s", InMessage.ByteLen(), *InMessage);
	TArray<uint8> Message = {MessageContent.AsUTF8(), MessageContent.ByteLen()};

	const uint8* Data = Message.GetData();
	int32 BytesToSend = Message.Num();
	while (BytesToSend > 0)
	{
		int32 BytesSent = 0;
		if (!ClientSocket->Send(Data, BytesToSend, BytesSent))
		{
			return false;
		}
		BytesToSend -= BytesSent;
		Data += BytesSent;
	}

	return true;
}

//~ Begin FRunnable interface
uint32 FVerseMessageServer::Run()
{
	Running.Set(true);

	// Run until requested to be done
	while (!StopRequested.GetValue())
	{
		// Process clients
		for (TPair<EClientId, FSocket*>& Client : Connections)
		{
			ProcessClient(Client.Key, Client.Value);
		}
		while (!PendingDisconnects.IsEmpty())
		{
			EClientId ClientId = PendingDisconnects.Pop();
			if (FSocket* Client = Connections.FindChecked(ClientId))
			{
				Client->Close();
				ISocketSubsystem::Get()->DestroySocket(Client);
				Connections.Remove(ClientId);
				OnClientDisconnectedEvent.Broadcast(ClientId);
				UE_LOGF(LogVerseMessageServer, Display, "Verse Message Server client %d disconnected.", int32(ClientId));
			}
		}

		// Check for incoming connections
		bool bReadReady = false;
		if (Socket->HasPendingConnection(bReadReady) && bReadReady)
		{
			FSocket* ClientSocket = Socket->Accept(VerseMessageServerName);
			if (ClientSocket)
			{
				ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get();

				TSharedPtr<FInternetAddr> Addr = SocketSubsystem->CreateInternetAddr();
				ClientSocket->GetAddress(*Addr);
				TSharedPtr<FInternetAddr> PeerAddr = SocketSubsystem->CreateInternetAddr();
				ClientSocket->GetPeerAddress(*PeerAddr);

				for (auto It = Connections.CreateIterator(); It; ++It)
				{
					TPair<EClientId, FSocket*>& PreviousConnection = *It;
					TSharedPtr<FInternetAddr> PreviousAddr = SocketSubsystem->CreateInternetAddr();
					PreviousConnection.Value->GetAddress(*PreviousAddr);
					TSharedPtr<FInternetAddr> PreviousPeerAddr = SocketSubsystem->CreateInternetAddr();
					PreviousConnection.Value->GetPeerAddress(*PreviousPeerAddr);
					if ((*Addr == *PreviousAddr) && (*PeerAddr == *PreviousPeerAddr))
					{
						// kill the previous connection
						PreviousConnection.Value->Close();
						ISocketSubsystem::Get()->DestroySocket(PreviousConnection.Value);
						It.RemoveCurrent();
						UE_LOGF(LogVerseMessageServer, Warning, "Killing Verse Message Server client connection %d because new client connected from same address.", int32(PreviousConnection.Key));
					}
				}

				EClientId NewClientId = EClientId(++ClientIdCounter);
				Connections.Add(NewClientId, ClientSocket);
				OnClientConnectedEvent.Broadcast(NewClientId);
				UE_LOGF(LogVerseMessageServer, Display, "Verse Message Server client %d connected.", EnumToUnderlyingType(NewClientId));
			}
		}

		// Wait 0.25s before running server loop again, or less if a stop is requested
		StopEvent->Wait(FTimespan::FromSeconds(0.25));
	}

	return true;
}

void FVerseMessageServer::Exit()
{
	PurgeConnections();
	Running.Reset();
	StopRequested.Reset();
	StopEvent->Reset();
}
//~ End FRunnable interface

//~ Begin FTickableGameObject interface
void FVerseMessageServer::Tick(float DeltaTime)
{
	TTuple<EClientId, uLang::CUTF8String> Message;
	while (IncomingMessageQueue.Dequeue(Message))
	{
		ProcessMessageFromClient(Message.Key, Message.Value);
	}
}

TStatId FVerseMessageServer::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(FVerseMessageServer, STATGROUP_Tickables);
}
//~ End FTickableGameObject interface

void FVerseMessageServer::ProcessClient(const EClientId ClientId, FSocket* ClientSocket)
{
	if (!ClientSocket)
	{
		UE_LOGF(LogVerseMessageServer, Display, "Error processing client (Id %i)! Could not get socket!", EnumToUnderlyingType(ClientId));
		return;
	}

	// Main message loop of this connection
	static constexpr int BufSize = 4096;
	int32 BytesRead = 0;
	int32 Size = 0;
	int32 ContentLength = 0;
	TArray<uint8> BufferUTF8;
	BufferUTF8.Reserve(4096);
	while (!StopRequested.GetValue() && ClientSocket->GetConnectionState() == SCS_Connected)
	{
		if (!ClientSocket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(0.25f)))
		{
			return;
		}

		BufferUTF8.SetNumUninitialized(BufSize);
		if (!ClientSocket->Recv(&BufferUTF8[0], BufSize - 1, BytesRead)) // Sockets.h - "false in case of a closed socket or an unrecoverable error"
		{
			PendingDisconnects.Add(ClientId);
			return;
		}

		if (BytesRead == 0)
		{
			return;
		}

		Size = BytesRead;
		BufferUTF8[Size] = 0; // Terminate with \0 so that string operations are safe
		const int8_t CLRF = 2;
		while (!StopRequested.GetValue())
		{
			// Did we read an entire line?
			const char* LineStart = (char*)&BufferUTF8[0];
			const char* LineEnd = FCStringAnsi::Strchr(LineStart, '\n');
			if (!LineEnd)
			{
				break;
			}

			// Is this the content length specification?
			if (FCStringAnsi::Strncmp(LineStart, ContentLengthText, sizeof(ContentLengthText) - 1) == 0)
			{
				ContentLength = ::atoi((char*)&BufferUTF8[sizeof(ContentLengthText) - 1]);
			}

			// Is this the separator between header and content?
			if (FCStringAnsi::Strncmp(LineStart, "\r\n", 2) == 0)
			{
				BufferUTF8.RemoveAt(0, CLRF);

				// Yes, process the message
				if (ContentLength)
				{
					// Read buffer into StringBuilder
					int32 BytesBuffered = FMath::Min(ContentLength, BufferUTF8.Num());
					uLang::CUTF8StringBuilder MessageBodyUTF8(uLang::CUTF8StringView{&BufferUTF8[0], &BufferUTF8[BytesBuffered]});
					BufferUTF8.RemoveAt(0, BytesBuffered);

					// Read additional bytes if necessary
					while (BytesBuffered < ContentLength && !!StopRequested.GetValue() == false)
					{
						if (!ClientSocket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(0.25f)))
						{
							continue;
						}

						if (!ClientSocket->Recv(&BufferUTF8[0], BufSize - 1, BytesRead))
						{
							continue;
						}

						BytesBuffered += BytesRead;
						MessageBodyUTF8.Append(uLang::CUTF8StringView{&BufferUTF8[0], &BufferUTF8[BytesRead]});
						BufferUTF8.RemoveAt(0, BytesRead);
					}

					if (!!StopRequested.GetValue() == false)
					{
						// We got a message! Queue it up
						IncomingMessageQueue.Enqueue(ClientId, MessageBodyUTF8.MoveToString());
					}
				}
				else
				{
					BufferUTF8.RemoveAt(0, CLRF);
				}
				Size -= ContentLength + CLRF;

				// Look for next message
				continue;
			}

			// Remove this line from the buffer and keep processing
			size_t LineLength = LineEnd - LineStart + 1;
			int32 LineLength32 = IntCastChecked<int32>(LineLength);
			BufferUTF8.RemoveAt(0, LineLength, EAllowShrinking::No);
			Size -= LineLength;
		}
	}
}

void FVerseMessageServer::ProcessMessageFromClient(const EClientId ClientId, const uLang::CUTF8StringView& Message)
{
	if (!ensure(Receiver))
	{
		UE_LOGF(LogVerseMessageServer, Error, "Could not process request for client (Id %i) as Receiver is null!", EnumToUnderlyingType(ClientId));
		return;
	}

	uLang::TOptional<uLang::CUTF8String> ResponseJSON = Receiver->OnReceiveMessage(Message, ClientId);
	if (ResponseJSON)
	{
		SendMessageToClient(*ResponseJSON, ClientId);
	}
	else if (ResponseJSON.GetResult() == uLang::EResult::Error)
	{
		UE_LOGF(LogVerseMessageServer, Display, "Error processing request message for client (Id %i)! MessageBody: %.*s", EnumToUnderlyingType(ClientId), (int)(Message._End - Message._Begin), (char*)Message._Begin);
	}
}

void FVerseMessageServer::PurgeConnections()
{
	for (TPair<EClientId, FSocket*>& Connection : Connections)
	{
		PendingDisconnects.Add(Connection.Key);
	}
	while (!PendingDisconnects.IsEmpty())
	{
		EClientId ClientId = PendingDisconnects.Pop();
		if (FSocket* Client = Connections.FindChecked(ClientId))
		{
			Client->Close();
			ISocketSubsystem::Get()->DestroySocket(Client);
			Connections.Remove(ClientId);
			UE_LOGF(LogVerseMessageServer, Display, "Verse Message Server client %d disconnected.", int32(ClientId));
		}
	}
}

} // namespace VerseMessageServer
