// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"
#include "Logging/StructuredLog.h"

DECLARE_LOG_CATEGORY_EXTERN(LogPlainPropsEngine, Log, All);

class FPlainPropsEngineModule final : public IModuleInterface
{
	virtual void StartupModule();
	virtual void ShutdownModule();
};