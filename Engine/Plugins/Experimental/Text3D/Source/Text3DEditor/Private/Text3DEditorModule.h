// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Modules/ModuleInterface.h"

class FText3DEditorModule final : public IModuleInterface
{
public:
	FText3DEditorModule() = default;

	//~ Begin IModuleInterface
	virtual void StartupModule() override;
	//~ End IModuleInterface
};