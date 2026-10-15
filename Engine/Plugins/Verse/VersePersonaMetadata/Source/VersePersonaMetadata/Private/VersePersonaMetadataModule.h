// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

#include "AIDescriptionAttribHandler.h"

class AUTORTFM_DISABLE FVersePersonaMetadataModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;

private:
	FAIDescriptionAttribHandler AIDescriptionHandler;
};
