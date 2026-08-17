// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY(LogJoule);

static bool GJOULEDumpEnabled = false;
static FAutoConsoleVariableRef CVarJOULEEnableDumps(
	TEXT("JOULE.EnableDumps"),
	GJOULEDumpEnabled,
	TEXT("Enable diagnostic dumps to disk"),
	ECVF_Default
);

bool JOULE::IsJOULEDumpEnabled()
{
	return GJOULEDumpEnabled;
}
