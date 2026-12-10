// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"

#include "Misc/ConfigCacheIni.h"
#include "Parameters/SubmitToolParameters.h"

class FConfigServiceClient;

class FSubmitToolParametersBuilder
{
public:
	FSubmitToolParametersBuilder();
	FSubmitToolParameters LoadConfigFromFiles();

	FGeneralParameters ReadGeneralParametersFromLocalConfig();
	// The same single file, then the User ini and -ini-file, so a user or a test can switch the service on.
	FConfigServiceParameters ReadConfigServiceParametersFromLocalConfig();
	// The files the SubmitToolDynamic and PlatformDynamic layers load, in layer order.
	TArray<FString> GetPrintOverlayFiles() const;
	// The config LoadConfigFromFiles loaded; null before it ran.
	const FConfigFile* FindLoadedConfig() const;
	// The inserted layers point at session files InClient deletes in its destructor.
	void AddConfigServiceLayers(const FConfigServiceClient& InClient);

private:
	TArray<FConfigLayer> ConfigHierarchy;
	FString LoadedIniFilename;
private:
	FGeneralParameters BuildGeneralParameters(const FConfigFile& InConfigFile);
	FJiraParameters BuildJiraParameters(const FConfigFile& InConfigFile);
	FTelemetryParameters GetTelemetryParameters(const FConfigFile& InConfigFile);
	FIntegrationParameters BuildIntegrationParameters(const FConfigFile& InConfigFile);
	TArray<FTagDefinition> BuildAvailableTags(const FConfigFile& InConfigFile);
	TMap<FString, FString> BuildValidators(const FConfigFile& InConfigFile);
	TMap<FString, FString> BuildPresubmitOperations(const FConfigFile& InConfigFile);
	FCopyLogParameters BuildCopyLogParameters(const FConfigFile& InConfigFile);
	FP4LockdownParameters BuildP4LockdownParameters(const FConfigFile& InConfigFile);
	FOAuthTokenParams BuildOAuthParameters(const FConfigFile& InConfigFile);
	FIncompatibleFilesParams BuildIncompatibleFilesParameters(const FConfigFile& InConfigFile);
	FHordeParameters BuildHordeParameters(const FConfigFile& InConfigFile);
	FAutoUpdateParameters BuildAutoUpdateParameters(const FConfigFile& InConfigFile);
	FLoreParameters BuildLoreParameters(const FConfigFile& InConfigFile);
	FConfigServiceParameters BuildConfigServiceParameters(const FConfigFile& InConfigFile);

};

