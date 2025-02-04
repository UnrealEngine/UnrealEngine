// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"

#include "LiveLinkHubExportServer.h"

class LIVELINKHUBEXPORTSERVER_API FLiveLinkHubExportServerModule
	: public IModuleInterface
{
public:

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	TSharedRef<FLiveLinkHubExportServer> GetExportServer();

private:

	TSharedPtr<FLiveLinkHubExportServer> ExportServer;
};