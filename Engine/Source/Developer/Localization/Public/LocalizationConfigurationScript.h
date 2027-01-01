// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreMinimal.h"
#include "HAL/Platform.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Optional.h"

#define UE_API LOCALIZATION_API

class ULocalizationTarget;

struct FLocalizationConfigurationScript : public FConfigFile
{
	void AddCommonSettings(FConfigSection&& Section)
	{
		Add(TEXT("CommonSettings"), Section);
	}

	void AddGatherTextStep(const uint32 Index, FConfigSection&& Section)
	{
		Add(FString::Printf( TEXT("GatherTextStep%u"), Index), MoveTemp(Section));
	}
};

namespace LocalizationConfigurationScript
{
	UE_API FString MakePathRelativeForCommandletProcess(const FString& Path, const bool IsUsingProjectFile);

	UE_API FString GetConfigDirectory(const ULocalizationTarget* const Target);
	UE_API FString GetDataDirectory(const ULocalizationTarget* const Target);

	UE_API TArray<FString> GetConfigPaths(const ULocalizationTarget* const Target);

	UE_API TArray<FString> GetOutputFilePaths(const ULocalizationTarget* const Target);

	UE_API FString GetManifestFileName(const ULocalizationTarget* const Target);
	UE_API FString GetManifestPath(const ULocalizationTarget* const Target);

	UE_API FString GetArchiveFileName(const ULocalizationTarget* const Target);
	UE_API FString GetArchivePath(const ULocalizationTarget* const Target, const FString& CultureName);
	
	UE_API FString GetDefaultPOFileName(const ULocalizationTarget* const Target);
	UE_API FString GetDefaultPOPath(const ULocalizationTarget* const Target, const FString& CultureName);
	
	UE_API FString GetDefaultDialogueScriptFileName(const ULocalizationTarget* const Target);
	UE_API FString GetDefaultDialogueScriptPath(const ULocalizationTarget* const Target, const FString& CultureName);
	
	UE_API FString GetLocResFileName(const ULocalizationTarget* const Target);
	UE_API FString GetLocResPath(const ULocalizationTarget* const Target, const FString& CultureName);

	UE_API FString GetLocMetaFileName(const ULocalizationTarget* const Target);
	UE_API FString GetLocMetaPath(const ULocalizationTarget* const Target);

	UE_API FString GetWordCountCSVFileName(const ULocalizationTarget* const Target);
	UE_API FString GetWordCountCSVPath(const ULocalizationTarget* const Target);

	UE_API FString GetConflictReportFileName(const ULocalizationTarget* const Target);
	UE_API FString GetConflictReportPath(const ULocalizationTarget* const Target);

	UE_API FLocalizationConfigurationScript GenerateGatherTextConfigFile(const ULocalizationTarget* const Target);
	UE_API FString GetGatherTextConfigPath(const ULocalizationTarget* const Target);

	UE_API FLocalizationConfigurationScript GenerateImportTextConfigFile(const ULocalizationTarget* const Target, const TOptional<FString> CultureName = TOptional<FString>(), const TOptional<FString> ImportPathOverride = TOptional<FString>());
	UE_API FString GetImportTextConfigPath(const ULocalizationTarget* const Target, const TOptional<FString> CultureName = TOptional<FString>());

	UE_API FLocalizationConfigurationScript GenerateExportTextConfigFile(const ULocalizationTarget* const Target, const TOptional<FString> CultureName = TOptional<FString>(), const TOptional<FString> ExportPathOverride = TOptional<FString>());
	UE_API FString GetExportTextConfigPath(const ULocalizationTarget* const Target, const TOptional<FString> CultureName = TOptional<FString>());

	UE_API FLocalizationConfigurationScript GenerateImportDialogueScriptConfigFile(const ULocalizationTarget* const Target, const TOptional<FString> CultureName = TOptional<FString>(), const TOptional<FString> ImportPathOverride = TOptional<FString>());
	UE_API FString GetImportDialogueScriptConfigPath(const ULocalizationTarget* const Target, const TOptional<FString> CultureName = TOptional<FString>());

	UE_API FLocalizationConfigurationScript GenerateExportDialogueScriptConfigFile(const ULocalizationTarget* const Target, const TOptional<FString> CultureName = TOptional<FString>(), const TOptional<FString> ExportPathOverride = TOptional<FString>());
	UE_API FString GetExportDialogueScriptConfigPath(const ULocalizationTarget* const Target, const TOptional<FString> CultureName = TOptional<FString>());

	UE_API FLocalizationConfigurationScript GenerateImportDialogueConfigFile(const ULocalizationTarget* const Target, const TOptional<FString> CultureName = TOptional<FString>());
	UE_API FString GetImportDialogueConfigPath(const ULocalizationTarget* const Target, const TOptional<FString> CultureName = TOptional<FString>());

	UE_API FLocalizationConfigurationScript GenerateWordCountReportConfigFile(const ULocalizationTarget* const Target);
	UE_API FString GetWordCountReportConfigPath(const ULocalizationTarget* const Target);

	UE_API FLocalizationConfigurationScript GenerateCompileTextConfigFile(const ULocalizationTarget* const Target, const TOptional<FString> CultureName = TOptional<FString>());
	UE_API FString GetCompileTextConfigPath(const ULocalizationTarget* const Target, const TOptional<FString> CultureName = TOptional<FString>());

	UE_API FLocalizationConfigurationScript GenerateRegenerateResourcesConfigFile(const ULocalizationTarget* const Target);
	UE_API FString GetRegenerateResourcesConfigPath(const ULocalizationTarget* const Target);
}

#undef UE_API
