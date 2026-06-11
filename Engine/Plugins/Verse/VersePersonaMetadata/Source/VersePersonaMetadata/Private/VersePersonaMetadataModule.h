// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

#include "AIDescriptionAttribHandler.h"

class FVersePersonaMetadataModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;

private:
	FAIDescriptionAttribHandler AIDescriptionHandler;
};
