// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "JOULE/Viz/JouleVizHistory.h"

class FJOULEVizModule : public IModuleInterface
{
public:
	static FJOULEVizModule& Get()
	{
		return FModuleManager::LoadModuleChecked<FJOULEVizModule>("JOULEViz");
	}

	JOULE::FJouleVizHistory& History()
	{
		return CaptureHistory;
	}

private:
	/** The captures the hosts of this process have recorded */
	JOULE::FJouleVizHistory CaptureHistory;
};
