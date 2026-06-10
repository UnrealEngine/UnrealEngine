// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

class IVerseMessageServerModule : public IModuleInterface
{
public:
	static inline IVerseMessageServerModule& Get()
	{
		return FModuleManager::LoadModuleChecked<IVerseMessageServerModule>("VerseMessageServer");
	}
};