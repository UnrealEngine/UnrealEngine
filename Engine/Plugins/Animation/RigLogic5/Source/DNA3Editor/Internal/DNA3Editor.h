// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

DNA3EDITOR_API DECLARE_LOG_CATEGORY_EXTERN(LogDNA3Editor, Log, All);

class FDNA3Editor : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};
