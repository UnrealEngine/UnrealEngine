// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

#include "Misc/ConfigCacheIni.h"
#include "Parameters/SubmitToolParameters.h"

class FSubmitToolParametersBuilder
{
public:
	FSubmitToolParametersBuilder();
	FSubmitToolParameters LoadConfigFromFiles();

private:
	TArray<FConfigLayer> ConfigHierarchy;
	TArray<FString> ProjectNames;
	FConfigFile* SubmitToolConfig = nullptr;
private:
	FGeneralParameters BuildGeneralParameters();
	FJiraParameters BuildJiraParameters(); 
	FTelemetryParameters GetTelemetryParameters();
	FIntegrationParameters BuildIntegrationParameters();
	TArray<FTagDefinition> BuildAvailableTags();
	TMap<FString, FString> BuildValidators();
	TMap<FString, FString> BuildPresubmitOperations();
	FCopyLogParameters BuildCopyLogParameters();
	FP4LockdownParameters BuildP4LockdownParameters();
	FOAuthTokenParams BuildOAuthParameters();
	FIncompatibleFilesParams BuildIncompatibleFilesParameters();
	FHordeParameters BuildHordeParameters();
	FAutoUpdateParameters BuildAutoUpdateParameters();

	
	FString SectionToText(const FConfigSection& InSection) const;
};
