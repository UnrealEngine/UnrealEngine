// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "CascadeConvOptions.h"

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
	 * Options control conversion behaviour (e.g. emitting Lightweight/stateless emitters where eligible).
	 */
	static CASCADENIAGARACONVERTERV2_API UNiagaraSystem* ConvertSystem(UParticleSystem* CascadeSystem, const FString& AssetSuffix = TEXT("_ConvertedV2"), FCascadeConvConversionReport* OutReport = nullptr, const FCascadeConvOptions& Options = FCascadeConvOptions());
};
