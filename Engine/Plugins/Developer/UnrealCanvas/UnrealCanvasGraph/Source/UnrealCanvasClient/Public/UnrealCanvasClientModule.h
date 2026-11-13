// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"

UNREALCANVASCLIENT_API DECLARE_LOG_CATEGORY_EXTERN(LogUnrealCanvasClient, Log, All);

class FUnrealCanvasClientModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};
