// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ConcertSettings.h"
#include "ConcertSyncServerLoop.h"
#include "ConcertLocalFileSharingService.h"

#include "Misc/CommandLine.h"
#include "RequiredProgramMainCPPInclude.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_APPLICATION(UnrealRecoverySvc, "UnrealRecoverySvc");

/**
 * Application entry point
 *
 * @param	ArgC	Command-line argument count
 * @param	ArgV	Argument strings
 */
INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	uint32 EditorProcessId = 0;

	FConcertSyncServerLoopInitArgs ServerLoopInitArgs;
	ServerLoopInitArgs.IdealFramerate = 30;
	ServerLoopInitArgs.SessionFlags = EConcertSyncSessionFlags::Default_DisasterRecoverySession;
	ServerLoopInitArgs.ServiceRole = TEXT("DisasterRecovery");
	ServerLoopInitArgs.ServiceFriendlyName = TEXT("Disaster Recovery Service");
	ServerLoopInitArgs.ServiceAutoArchiveSessionFilter.bIncludeIgnoredActivities = true;
	ServerLoopInitArgs.FileSharingService = MakeShared<FConcertLocalFileSharingService>(ServerLoopInitArgs.ServiceRole);
	ServerLoopInitArgs.bShowConsole = false;

	ServerLoopInitArgs.GetServerConfigFunc = [&EditorProcessId]() -> const UConcertServerConfig*
	{
		FParse::Value(FCommandLine::Get(), TEXT("-EDITORPID="), EditorProcessId);
		if (EditorProcessId)
		{
			UE_LOGF(LogSyncServer, Display, "Watching Editor process %d", EditorProcessId);
		}
		else
		{
			UE_LOGF(LogSyncServer, Error, "Invalid -EditorPID argument. Cannot continue!");
			return nullptr;
		}

		// The UDP message tunnel re-sends traffic from remote peers on the local network, from a local address, which would defeat
		// the local-only filter. Disaster recovery never needs it. Read the settings object that the transport uses rather than the
		// config: the transport imports the value with FBoolProperty::ImportText, which accepts values that GConfig::GetBool reads as
		// false (such as "True ; comment"). Looked up by name so that this module does not depend on UdpMessaging, which is loaded
		// before this function runs.
		const UClass* UdpMessagingSettingsClass = FindObject<UClass>(nullptr, TEXT("/Script/UdpMessaging.UdpMessagingSettings"));
		const FBoolProperty* EnableTunnelProperty = UdpMessagingSettingsClass ? FindFProperty<FBoolProperty>(UdpMessagingSettingsClass, TEXT("EnableTunnel")) : nullptr;
		if (!EnableTunnelProperty)
		{
			UE_LOGF(LogSyncServer, Error, "UdpMessagingSettings.EnableTunnel not found, cannot verify that the UDP message tunnel is disabled. Cannot continue!");
			return nullptr;
		}
		if (EnableTunnelProperty->GetPropertyValue_InContainer(UdpMessagingSettingsClass->GetDefaultObject()))
		{
			UE_LOGF(LogSyncServer, Error, "The UDP message tunnel is enabled (UdpMessagingSettings.EnableTunnel). Disaster recovery only accepts local traffic and cannot run with the tunnel. Cannot continue!");
			return nullptr;
		}

		UConcertServerConfig* ServerConfig = IConcertSyncServerModule::Get().ParseServerSettings(FCommandLine::Get());
		ServerConfig->bAutoArchiveOnReboot = false; // Skip archiving, this can takes several minutes. It is more efficient to leave the live session as it and 'copy' it on demand (to restore).
		ServerConfig->bAutoArchiveOnShutdown = false; // Skip archiving, this can takes several minutes. It is more efficient to leave the live session as it and 'copy' it on demand (to restore).
		ServerConfig->EndpointSettings.RemoteEndpointTimeoutSeconds = 0; // Ensure the endpoints never time out (and are kept alive automatically by Concert).
		ServerConfig->bMountDefaultSessionRepository = false; // Let the client mount its own repository to support concurrent service and avoid them to access the same non-sharable database files.
		ServerConfig->AuthorizedClientKeys.Add(ServerConfig->ServerName); // The disaster recovery client is configured to use the unique server name as key to identify itself.
		return ServerConfig;
	};

	FTSTicker::GetCoreTicker().AddTicker(TEXT("CheckEditorHealth"), 1.0f, [&EditorProcessId](float)
	{
		if (!FPlatformProcess::IsApplicationRunning(EditorProcessId))
		{
			UE_LOGF(LogSyncServer, Warning, "Editor process %d lost! Requesting exit.", EditorProcessId);
			FPlatformMisc::RequestExit(false);
		}
		return true;
	});

	// Disaster recovery only serves the editor that spawned it on this machine. Drop packets from other machines in the UDP transport,
	// before they reach the message bus: the server name used as client key is visible on the network and is not a secret. The switch
	// is placed first so that it takes precedence over any value passed on the command line.
	const FString CommandLine = FString(TEXT("-UDPMESSAGING_TRANSPORT_LOCAL_ONLY=true ")) + FCommandLine::BuildFromArgV(nullptr, ArgC, ArgV, nullptr);
	return ConcertSyncServerLoop(*CommandLine, ServerLoopInitArgs);
}
