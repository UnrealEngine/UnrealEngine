// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

class FDNA3ToolsLib : public IModuleInterface
{
public:
	void StartupModule() override;
	void ShutdownModule() override;
};
