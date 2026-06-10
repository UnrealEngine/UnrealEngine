// Copyright Epic Games, Inc. All Rights Reserved.

// Must include its own header first
#include "SolarisDebuggee.h"
#include "SolarisDebugMessage.h"
#include "UObject/Script.h"
#include "Blueprint/BlueprintExceptionInfo.h"

FSolarisDebuggee::FSolarisDebuggee()
	: ClientInterface(nullptr)
	, NumBreakpointListeners(0)
{
}

FSolarisDebuggee::~FSolarisDebuggee()
{
	// Manually delete all connections so we can sanity check the handle below
	Connections.Reset();

	if (!ensure(!ScriptExceptionHandle.IsValid()))
	{
		FBlueprintCoreDelegates::OnScriptException.Remove(ScriptExceptionHandle);
	}
}

void FSolarisDebuggee::SetDatabase(TSharedPtr<FSolarisDebugDatabase> InDatabase)
{
	AutoRTFM::UnreachableIfClosed();
	for (const TUniquePtr<FSolarisDebuggeeConnection>& Connection : Connections)
	{
		Connection->SetDatabase(InDatabase);
	}

	Database = InDatabase;
}

void FSolarisDebuggee::EnableBreakpointHandling(bool bEnable)
{
	// Only install exception handler when we are actually interested in breakpoints
	if (bEnable)
	{
		if (NumBreakpointListeners == 0)
		{
			ScriptExceptionHandle = FBlueprintCoreDelegates::OnScriptException.AddRaw(this, &FSolarisDebuggee::OnScriptException);
		}
		++NumBreakpointListeners;
	}
	else
	{
		--NumBreakpointListeners;
		if (NumBreakpointListeners == 0)
		{
			FBlueprintCoreDelegates::OnScriptException.Remove(ScriptExceptionHandle);
			ScriptExceptionHandle.Reset();
		}
	}
}

void FSolarisDebuggee::Configure(ISolarisDebugClients* InClientInterface)
{
	if (ensure(!ClientInterface || !InClientInterface)) // For now, only single configuration allowed
	{
		ClientInterface = InClientInterface;
	}
}

void FSolarisDebuggee::ProcessMessageFromClient(const FSolarisDebugMessage& Message)
{
	AutoRTFM::UnreachableIfClosed("#jira SOL-8416");
	int32 ClientIndex = Connections.IndexOfByPredicate([&Message] AUTORTFM_OPEN (const TUniquePtr<FSolarisDebuggeeConnection>& Connection)
	{
		return Connection->GetClientId() == Message.ClientId;
	});

	switch (Message.Command)
	{
	case ESolarisDebugMessageCommand::Connect:
		if (ensure(ClientIndex == INDEX_NONE))
		{
			Connections.Emplace(new FSolarisDebuggeeConnection(this, Message.ClientId, Database));
		}
		break;

	case ESolarisDebugMessageCommand::Disconnect:
		if (ClientIndex != INDEX_NONE) // No harm if the client is already gone
		{
			Connections.RemoveAtSwap(ClientIndex);
		}
		break;

	case ESolarisDebugMessageCommand::Message:
		if (ensure(ClientIndex != INDEX_NONE))
		{
			FSolarisDebuggeeConnection* Connection = Connections[ClientIndex].Get();
			Connection->ProcessMessage(Message.MessageBodyUTF8);
			if (Connection->IsDisconnectRequested())
			{
				// Tell client to disconnect
				if (ensure(ClientInterface))
				{
					ClientInterface->ProcessMessageForClient({ Message.ClientId, ESolarisDebugMessageCommand::Disconnect, {} });
				}

				// Then forget the connection
				Connections.RemoveAtSwap(ClientIndex);
			}
		}
		break;

	case ESolarisDebugMessageCommand::PackageMapping:
		// The mapping can be either for a specific client or for all clients
		if (ClientIndex != INDEX_NONE)
		{
			Connections[ClientIndex]->ProcessPackageMapping(Message.MessageBodyUTF8);
		}
		else
		{
			// If no client is specified, broadcast to all connections
			for (const TUniquePtr<FSolarisDebuggeeConnection>& Connection : Connections)
			{
				Connection->ProcessPackageMapping(Message.MessageBodyUTF8);
			}
		}
		break;

	default:
		ensure(false);
		break;
	}
}

void FSolarisDebuggee::OnScriptException(const UObject* ActiveObject, const FFrame& StackFrame, const FBlueprintExceptionInfo& Info)
{
	AutoRTFM::UnreachableIfClosed("#jira SOL-8416");

	if (Info.GetType() == EBlueprintExceptionType::Breakpoint)
	{
		for (const TUniquePtr<FSolarisDebuggeeConnection>& Connection : Connections)
		{
			Connection->OnBreakpointHit(ActiveObject, StackFrame);
		}
	}
}
