// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"

// Contract-only module: no startup work, the registry is a lazy singleton and backends self-register.
IMPLEMENT_MODULE(FDefaultModuleImpl, WidgetFinderCore);
