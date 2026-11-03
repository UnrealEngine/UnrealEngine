// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGToolsetModule.h"

#include "PCGToolset.h"
#include "PCGSpatialToolset.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

DEFINE_LOG_CATEGORY(LogPCGToolset);

#define LOCTEXT_NAMESPACE "FPCGToolsetModule"

void FPCGToolsetModule::StartupModule()
{
	UToolsetRegistry::RegisterToolsetClass(UPCGToolset::StaticClass());
	UToolsetRegistry::RegisterToolsetClass(UPCGSpatialToolset::StaticClass());
}

void FPCGToolsetModule::ShutdownModule()
{
	UToolsetRegistry::UnregisterToolsetClass(UPCGToolset::StaticClass());
	UToolsetRegistry::UnregisterToolsetClass(UPCGSpatialToolset::StaticClass());
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FPCGToolsetModule, PCGToolset)