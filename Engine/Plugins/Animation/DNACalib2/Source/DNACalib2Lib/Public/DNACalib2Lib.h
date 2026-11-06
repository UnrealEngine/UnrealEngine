// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#ifndef DNACALIB2_MODULE_DISCARD

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

DECLARE_LOG_CATEGORY_EXTERN(LogDNACalib2Lib, Log, All);

class FDNACalib2Lib : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

#endif  // DNACALIB2_MODULE_DISCARD
