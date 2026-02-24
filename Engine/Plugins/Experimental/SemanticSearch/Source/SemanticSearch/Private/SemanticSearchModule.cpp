// Copyright Epic Games, Inc. All Rights Reserved.

#include "SemanticSearchModule.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogSemanticSearch);

IMPLEMENT_MODULE(FSemanticSearchModule, SemanticSearch)
void FSemanticSearchModule::StartupModule()
{
	UE_LOG(LogSemanticSearch, Log, TEXT("SemanticSearch module starting up"));
}

void FSemanticSearchModule::ShutdownModule()
{
	UE_LOG(LogSemanticSearch, Log, TEXT("SemanticSearch module shutting down"));
}
