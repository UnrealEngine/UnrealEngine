// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"
#include "Logging/LogMacros.h"


MUTABLERUNTIME_API DECLARE_LOG_CATEGORY_EXTERN(LogMutableCore, Log, All);


class MUTABLERUNTIME_API FMutableRuntimeModule : public IModuleInterface
{
public:

	// IModuleInterface 
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

};
