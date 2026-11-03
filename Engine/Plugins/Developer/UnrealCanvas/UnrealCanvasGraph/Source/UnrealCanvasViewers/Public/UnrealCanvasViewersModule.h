// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"

UNREALCANVASVIEWERS_API DECLARE_LOG_CATEGORY_EXTERN(LogUnrealCanvasViewers, Log, All);

class FUnrealCanvasViewersModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};
