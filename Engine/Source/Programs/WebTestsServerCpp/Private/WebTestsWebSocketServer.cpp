// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "IWebSocketClientConnection.h"
#include "IWebSocketServer.h"
#include "WebSocketServerModule.h"

void StartWebSocketServer(uint32 Port)
{
	TSharedPtr<IWebSocketServer> WsServer = FWebSocketServerModule::Get().GetWebSocketServer(Port);

	WsServer->OnConnected([](TSharedRef<IWebSocketClientConnection> Conn)
	{
		UE_LOG(LogWebSocketServer, Display, TEXT("WS  CONNECT  %s"), *Conn->GetPath());
	});

	WsServer->OnMessage([](TSharedRef<IWebSocketClientConnection> Conn, const FString& Msg)
	{
		const FString Path = Conn->GetPath();
		UE_LOG(LogWebSocketServer, Display, TEXT("WS  MESSAGE  path='%s' msg='%s'"), *Path, *Msg);
		if (Path.EndsWith(TEXT("/echo/")))
		{
			UE_LOG(LogWebSocketServer, Display, TEXT("WS  ECHO     sending back '%s'"), *Msg);
			Conn->SendText(Msg);
		}
		else if (Path.EndsWith(TEXT("/close_on_receive_message/")))
		{
			UE_LOG(LogWebSocketServer, Display, TEXT("WS  CLOSE    closing connection"));
			Conn->Close(1000);
		}
	});

	WsServer->OnDisconnected([](TSharedRef<IWebSocketClientConnection> Conn)
	{
		UE_LOG(LogWebSocketServer, Display, TEXT("WS  DISCONNECT %s"), *Conn->GetPath());
	});

	FWebSocketServerModule::Get().StartAllServers();
	UE_LOG(LogWebSocketServer, Display, TEXT("WebSocket server listening on ws://0.0.0.0:%d/"), Port);
}
