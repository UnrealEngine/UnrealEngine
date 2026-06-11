// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

class IVerseSimulationModule : public IModuleInterface
{
public:
	static VERSESIMULATION_API IVerseSimulationModule& Get();
};
