// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/CascadeConvMaterialConversion.h"
#include "Core/CascadeNiagaraConversionTypes.h"

/** Per-emitter conversion result, captured for the batch-convert commandlet's report. */
struct FCascadeConvEmitterReport
{
	FString EmitterName;
	bool bCascadeLocalSpace = false;
	bool bNiagaraLocalSpace = false;
	TArray<FCascadeConvMessage> Messages;
};

/** Aggregated result of converting one Cascade system, used to produce the commandlet report. */
struct FCascadeConvConversionReport
{
	FString SourceAssetPath;
	FString ConvertedAssetPath;
	bool bSuccess = false;
	TArray<FCascadeConvEmitterReport> Emitters;

	/** Long package names of materials created or changed by this conversion, to save before the system. */
	TArray<FString> ModifiedMaterialPackages;

	/** Verified material edits made during conversion; does not imply the packages were saved. */
	TArray<CascadeConvMaterials::FMaterialChange> MaterialChanges;

	TArray<FString> SaveErrors;

	/** Why this asset was not attempted after an unsafe UpdateExisting failure. */
	FString SkipReason;

	/** Niagara compile errors on the converted system, collected after WaitForCompilationComplete (one per error event). */
	TArray<FString> CompileErrors;
};
