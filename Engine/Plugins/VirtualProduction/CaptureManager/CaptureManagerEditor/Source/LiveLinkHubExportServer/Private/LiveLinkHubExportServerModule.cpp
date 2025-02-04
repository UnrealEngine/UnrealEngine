// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkHubExportServerModule.h"

void FLiveLinkHubExportServerModule::StartupModule()
{
	ExportServer = MakeShared<FLiveLinkHubExportServer>();

	ExportServer->Start();
}

void FLiveLinkHubExportServerModule::ShutdownModule()
{
	ExportServer->Stop();
}

TSharedRef<FLiveLinkHubExportServer> FLiveLinkHubExportServerModule::GetExportServer()
{
	return ExportServer.ToSharedRef();
}

IMPLEMENT_MODULE(FLiveLinkHubExportServerModule, LiveLinkHubExportServer)