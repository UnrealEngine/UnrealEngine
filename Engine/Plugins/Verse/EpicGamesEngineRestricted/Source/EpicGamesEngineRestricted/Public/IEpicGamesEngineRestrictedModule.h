// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

class IEpicGamesEngineRestrictedModule : public IModuleInterface
{
public:
	static EPICGAMESENGINERESTRICTED_API IEpicGamesEngineRestrictedModule& Get();
};
