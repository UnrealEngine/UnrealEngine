// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataValidationTelemetry.h"

#include "CoreGlobals.h"
#include "EditorValidatorSubsystem.h"
#include "UObject/TopLevelAssetPath.h"

namespace UE::Telemetry::DataValidation
{

FValidateAssets::FValidateAssets(const FValidateAssetsSettings& InSettings)
{
	Mode = IsRunningCommandlet() ? EValidationMode::Commandlet : EValidationMode::Editor;

	bSkipExcludedDirectories = InSettings.bSkipExcludedDirectories;
	ValidationUsecase = InSettings.ValidationUsecase;
	bLoadAssetsForValidation = InSettings.bLoadAssetsForValidation;
	bUnloadAssetsLoadedForValidation = InSettings.bUnloadAssetsLoadedForValidation;
	bLoadExternalObjectsForValidation = InSettings.bLoadExternalObjectsForValidation;
	bCaptureAssetLoadLogs = InSettings.bCaptureAssetLoadLogs;
	bCaptureLogsDuringValidation = InSettings.bCaptureLogsDuringValidation;
	bCaptureWarningsDuringValidationAsErrors = InSettings.bCaptureWarningsDuringValidationAsErrors;
	MaxAssetsToValidate = InSettings.MaxAssetsToValidate;
	bValidateReferencersOfDeletedAssets = InSettings.bValidateReferencersOfDeletedAssets;
}

void FValidateAssets::SetResults(EDataValidationResult InOverallResult, const FValidateAssetsResults& InResults)
{
	Result = InOverallResult;
	NumRequested = InResults.NumRequested;
	NumExternalObjects = InResults.NumExternalObjects;
	NumChecked = InResults.NumChecked;
	NumValid = InResults.NumValid;
	NumInvalid = InResults.NumInvalid;
	NumSkipped = InResults.NumSkipped;
	NumWarnings = InResults.NumWarnings;
	NumUnableToValidate = InResults.NumUnableToValidate;
	bAssetLimitReached = InResults.bAssetLimitReached;
	bWasCancelled = InResults.bWasCancelled;
	LoadDurationSeconds = InResults.LoadDurationSeconds;
	NumLoaded = InResults.NumLoaded;
	UnloadDurationSeconds = InResults.UnloadDurationSeconds;
	CompileWaitSeconds = InResults.CompileWaitSeconds;
	ExternalObjectLoadDurationSeconds = InResults.ExternalObjectLoadDurationSeconds;
	NumExternalObjectsLoaded = InResults.NumExternalObjectsLoaded;
	ExternalObjectUnloadDurationSeconds = InResults.ExternalObjectUnloadDurationSeconds;
	for (const TPair<FTopLevelAssetPath, ::FValidatorStatistics>& Pair : InResults.ValidatorStatistics)
	{
		FValidatorStatistics& Stats = ValidatorStatistics.FindOrAdd(Pair.Key);
		Stats.AssetsValidated += Pair.Value.AssetsValidated;
		Stats.AssetsAddedForValidation += Pair.Value.AssetsAddedForValidation;
		Stats.AssetsInvalid += Pair.Value.AssetsInvalid;
		Stats.NumErrors += Pair.Value.NumErrors;
		Stats.NumWarnings += Pair.Value.NumWarnings;
	}
}

}