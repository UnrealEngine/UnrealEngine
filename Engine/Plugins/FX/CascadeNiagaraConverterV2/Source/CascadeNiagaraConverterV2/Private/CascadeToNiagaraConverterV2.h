// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UNiagaraSystem;
class UParticleSystem;
struct FCascadeConvConversionReport;

/** Orchestrates conversion of a Cascade UParticleSystem into a new Niagara UNiagaraSystem asset. */
class FCascadeToNiagaraConverterV2
{
public:
	/**
	 * Convert the supplied Cascade system, creating a new Niagara system asset named <Name><AssetSuffix>.
	 * If OutReport is non-null, it is populated with per-emitter messages and local-space values (for tooling).
	 */
	static UNiagaraSystem* ConvertSystem(UParticleSystem* CascadeSystem, const FString& AssetSuffix = TEXT("_ConvertedV2"), FCascadeConvConversionReport* OutReport = nullptr);
};
